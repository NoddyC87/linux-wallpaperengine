#include "CModel.h"

#include "WallpaperEngine/Data/Parsers/MdlParser.h"
#include "WallpaperEngine/Logging/Log.h"
#include "WallpaperEngine/Render/RenderContext.h"

using namespace WallpaperEngine;
using namespace WallpaperEngine::Render;
using namespace WallpaperEngine::Render::Objects;
using namespace WallpaperEngine::Data::Parsers;

const Material* CModel::firstMaterial (const ModelLayer& model) {
    for (const auto& material : model.materials) {
	if (material != nullptr && !material->passes.empty ()) {
	    return material.get ();
	}
    }
    return nullptr;
}

CModel::CModel (Wallpapers::CScene& scene, const ModelLayer& model) :
    CObject (scene, model), CRenderable (scene, model, *firstMaterial (model)), m_model (model) { }

CModel::~CModel () { this->release (); }

void CModel::release () {
    for (auto& part : this->m_parts) {
	for (const auto& draw : part.draws) {
	    delete draw->pass;
	    glDeleteVertexArrays (1, &draw->vao);
	}
	glDeleteBuffers (1, &part.vertices);
	glDeleteBuffers (1, &part.indices);
	glDeleteVertexArrays (1, &part.depthVao);
    }
    this->m_parts.clear ();
}

void CModel::rebuild () {
    this->release ();
    this->build ();
}

void CModel::meshChanged (const size_t mesh, const bool vertices, const bool indices) {
    if (mesh >= this->m_model.mesh.meshes.size ()) {
	return;
    }
    const auto& data = this->m_model.mesh.meshes[mesh];
    for (auto& part : this->m_parts) {
	if (part.mesh != mesh) {
	    continue;
	}
	const GLenum type = data.wideIndices ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT;
	if (data.vertices.size () > part.vertexBytes || data.indices.size () > part.indexBytes
	    || type != part.indexType) {
	    this->rebuild ();
	    return;
	}
	if (vertices) {
	    glBindBuffer (GL_ARRAY_BUFFER, part.vertices);
	    glBufferSubData (
		GL_ARRAY_BUFFER, 0, static_cast<GLsizeiptr> (data.vertices.size ()), data.vertices.data ()
	    );
	    glBindBuffer (GL_ARRAY_BUFFER, 0);
	}
	if (indices) {
	    // index buffers are bound through a vertex array: use the part's own
	    GLint previousVao = 0;
	    glGetIntegerv (GL_VERTEX_ARRAY_BINDING, &previousVao);
	    if (!part.draws.empty ()) {
		glBindVertexArray (part.draws.front ()->vao);
		glBufferSubData (
		    GL_ELEMENT_ARRAY_BUFFER, 0, static_cast<GLsizeiptr> (data.indices.size ()), data.indices.data ()
		);
		glBindVertexArray (static_cast<GLuint> (previousVao));
	    }
	    part.indexCount = static_cast<GLsizei> (data.indexCount ());
	    for (const auto& draw : part.draws) {
		draw->indexCount = part.indexCount;
	    }
	}
	return;
    }
}

void CModel::drawDepth (const GLint matrixLocation, const glm::mat4& viewProjection) {
    const auto& scene = this->getScene ();
    const glm::mat4 matrix
	= viewProjection * scene.getSceneToDraw (this->m_model) * scene.getWorldMatrix (this->m_model);
    glUniformMatrix4fv (matrixLocation, 1, GL_FALSE, &matrix[0][0]);
    for (const auto& part : this->m_parts) {
	if (part.depthVao == GL_NONE) {
	    continue;
	}
	glBindVertexArray (part.depthVao);
	glDrawElements (GL_TRIANGLES, part.indexCount, part.indexType, nullptr);
    }
}

Effects::CPass* CModel::findPass (int index) const {
    for (const auto& part : this->m_parts) {
	for (const auto& draw : part.draws) {
	    if (index-- == 0) {
		return draw->pass;
	    }
	}
    }
    return nullptr;
}

bool CModel::bounds (const ModelLayer& model, glm::vec3& boxMin, glm::vec3& boxMax) {
    if (model.mesh.hasBounds) {
	boxMin = model.mesh.boundsMin;
	boxMax = model.mesh.boundsMax;
	return true;
    }
    bool any = false;
    for (const auto& mesh : model.mesh.meshes) {
	if (!mesh.hasBounds) {
	    continue;
	}
	boxMin = any ? glm::min (boxMin, mesh.boundsMin) : mesh.boundsMin;
	boxMax = any ? glm::max (boxMax, mesh.boundsMax) : mesh.boundsMax;
	any = true;
    }
    return any;
}

void CModel::setup () {
    CObject::setup ();

    // what a pass without a texture of its own reads
    this->detectTexture ();
    if (this->m_texture == nullptr) {
	this->m_texture = this->getContext ().resolveTexture ("util/white");
    }
    this->m_passFBOProvider = std::make_shared<FBOProvider> (this);
    if (!this->m_model.mesh.bones.empty ()) {
	this->m_rig = std::make_unique<PuppetRig> (this->m_model.mesh, this->m_model.animationLayers);
    }
    this->build ();
}

void CModel::animate () {
    if (this->m_rig == nullptr || this->m_rig->idle ()) {
	return;
    }
    this->m_rig->step (*this->getScene ().getFrametime ());
    const auto& palette = this->m_rig->skeleton ().palette;
    for (const auto& part : this->m_parts) {
	const auto& mesh = this->m_model.mesh.meshes[part.mesh];
	const auto moved = PuppetAnimator::skinVertices (mesh, palette);
	if (moved.size () > part.vertexBytes) {
	    continue;
	}
	glBindBuffer (GL_ARRAY_BUFFER, part.vertices);
	glBufferSubData (GL_ARRAY_BUFFER, 0, static_cast<GLsizeiptr> (moved.size ()), moved.data ());
    }
    glBindBuffer (GL_ARRAY_BUFFER, 0);
}

void CModel::build () {
    GLint previousVao = 0;
    glGetIntegerv (GL_VERTEX_ARRAY_BINDING, &previousVao);
    // index buffers are bound through a vertex array: fill them through one of their own, so no
    // other array ends up pointing at them
    GLuint upload = GL_NONE;
    glGenVertexArrays (1, &upload);

    for (size_t index = 0; index < this->m_model.mesh.meshes.size (); index++) {
	const auto& mesh = this->m_model.mesh.meshes[index];
	const Material* material
	    = index < this->m_model.materials.size () ? this->m_model.materials[index].get () : nullptr;
	if (material == nullptr) {
	    continue;
	}

	Part& part = this->m_parts.emplace_back ();
	part.mesh = index;
	part.vertexBytes = mesh.vertices.size ();
	part.indexBytes = mesh.indices.size ();
	part.indexCount = static_cast<GLsizei> (mesh.indexCount ());
	part.indexType = mesh.wideIndices ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT;
	glBindVertexArray (upload);
	glGenBuffers (1, &part.vertices);
	glBindBuffer (GL_ARRAY_BUFFER, part.vertices);
	glBufferData (
	    GL_ARRAY_BUFFER, static_cast<GLsizeiptr> (mesh.vertices.size ()), mesh.vertices.data (), GL_DYNAMIC_DRAW
	);
	glGenBuffers (1, &part.indices);
	glBindBuffer (GL_ELEMENT_ARRAY_BUFFER, part.indices);
	glBufferData (
	    GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr> (mesh.indices.size ()), mesh.indices.data (),
	    GL_DYNAMIC_DRAW
	);

	const auto layout = MdlParser::layout (mesh.vertexFlags);
	for (const auto& attribute : layout) {
	    if (std::string (attribute.name) != "a_Position") {
		continue;
	    }
	    glGenVertexArrays (1, &part.depthVao);
	    glBindVertexArray (part.depthVao);
	    glBindBuffer (GL_ARRAY_BUFFER, part.vertices);
	    glBindBuffer (GL_ELEMENT_ARRAY_BUFFER, part.indices);
	    glEnableVertexAttribArray (0);
	    glVertexAttribPointer (
		0, 3, GL_FLOAT, GL_FALSE, static_cast<GLsizei> (mesh.stride),
		reinterpret_cast<const void*> (static_cast<uintptr_t> (attribute.offset))
	    );
	}

	for (const auto& materialPass : material->passes) {
	    Effects::CPass* pass = nullptr;
	    try {
		pass = new Effects::CPass (
		    *this, this->m_passFBOProvider, *materialPass, std::nullopt, std::nullopt, std::nullopt
		);
	    } catch (const std::exception& error) {
		sLog.error (
		    "Model ", this->m_model.filename, ": cannot use the shader ", materialPass->shader, " (",
		    error.what (), ")"
		);
		continue;
	    }
	    pass->setMesh (true);
	    pass->setDestination (this->getScene ().getFBO ());
	    pass->setInput (this->m_texture);
	    pass->setModelMatrix (&this->m_modelMatrix);
	    pass->setViewProjectionMatrix (&this->m_viewProjection);
	    pass->setModelViewProjectionMatrix (&this->m_mvp);
	    pass->setModelViewProjectionMatrixInverse (&this->m_mvpInverse);

	    auto& draw = part.draws.emplace_back (std::make_unique<Draw> ());
	    draw->pass = pass;

	    // the mesh's values, for the names this pass's shader uses
	    glGenVertexArrays (1, &draw->vao);
	    glBindVertexArray (draw->vao);
	    glBindBuffer (GL_ARRAY_BUFFER, part.vertices);
	    glBindBuffer (GL_ELEMENT_ARRAY_BUFFER, part.indices);
	    for (const auto& attribute : layout) {
		const GLint location = glGetAttribLocation (pass->getProgramID (), attribute.name);
		if (location < 0) {
		    continue;
		}
		glEnableVertexAttribArray (location);
		const auto* offset = reinterpret_cast<const void*> (static_cast<uintptr_t> (attribute.offset));
		if (attribute.integer) {
		    glVertexAttribIPointer (
			location, attribute.components, GL_UNSIGNED_INT, static_cast<GLsizei> (mesh.stride), offset
		    );
		} else {
		    glVertexAttribPointer (
			location, attribute.components, GL_FLOAT, GL_FALSE, static_cast<GLsizei> (mesh.stride), offset
		    );
		}
	    }

	    Draw* raw = draw.get ();
	    raw->indexCount = part.indexCount;
	    raw->indexType = part.indexType;
	    pass->setGeometryCallback (
		[raw] () {
		    glGetIntegerv (GL_VERTEX_ARRAY_BINDING, &raw->previousVao);
		    glBindVertexArray (raw->vao);
		},
		[raw] () { glDrawElements (GL_TRIANGLES, raw->indexCount, raw->indexType, nullptr); },
		[raw] () { glBindVertexArray (static_cast<GLuint> (raw->previousVao)); }
	    );
	}
    }

    glBindVertexArray (static_cast<GLuint> (previousVao));
    glDeleteVertexArrays (1, &upload);
    glBindBuffer (GL_ARRAY_BUFFER, 0);
}

void CModel::render () {
    if (!this->isEffectivelyVisible ()) {
	return;
    }
    this->animate ();

    const auto& scene = this->getScene ();
    this->m_modelMatrix = scene.getSceneToDraw (this->m_model) * scene.getWorldMatrix (this->m_model);
    this->m_viewProjection = scene.getCamera ().getProjection () * scene.getCamera ().getLookAt ();
    if (this->m_model.perspective && !scene.isPerspective ()) {
	// a model with depth in a flat scene
	this->m_viewProjection = scene.getCamera ().getFlatPerspective (scene.getScene ().perspectiveOverrideFov);
    }
    this->m_mvp = this->m_viewProjection * this->m_modelMatrix;
    this->m_mvpInverse = glm::inverse (this->m_mvp);

    for (const auto& part : this->m_parts) {
	for (const auto& draw : part.draws) {
	    draw->pass->render ();
	}
    }
}
