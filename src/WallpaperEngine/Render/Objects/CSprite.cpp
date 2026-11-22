#include "CSprite.h"

#include "WallpaperEngine/Logging/Log.h"
#include "WallpaperEngine/Render/RenderContext.h"

using namespace WallpaperEngine;
using namespace WallpaperEngine::Render;
using namespace WallpaperEngine::Render::Objects;

CSprite::CSprite (Wallpapers::CScene& scene, const SpriteLayer& sprite) :
    CObject (scene, sprite), CRenderable (scene, sprite, *sprite.material), m_sprite (sprite) { }

CSprite::~CSprite () {
    delete this->m_pass;
    glDeleteVertexArrays (1, &this->m_vao);
    glDeleteBuffers (1, &this->m_vertices);
    glDeleteVertexArrays (1, &this->m_probeVao);
    glDeleteProgram (this->m_probeProgram);
    glDeleteQueries (2, this->m_queries);
}

void CSprite::setup () {
    CObject::setup ();

    this->detectTexture ();
    if (this->m_texture == nullptr) {
	this->m_texture = this->getContext ().resolveTexture ("util/white");
    }
    this->m_passFBOProvider = std::make_shared<FBOProvider> (this);

    this->m_pass = new Effects::CPass (
	*this, this->m_passFBOProvider, *this->m_sprite.material->passes.front (), std::nullopt, std::nullopt,
	std::nullopt
    );
    this->m_pass->setDestination (this->getScene ().getFBO ());
    this->m_pass->setInput (this->m_texture);
    this->m_pass->setModelMatrix (&this->m_modelMatrix);
    this->m_pass->setViewProjectionMatrix (&this->m_viewProjection);
    this->m_pass->setModelViewProjectionMatrix (&this->m_mvp);
    this->m_pass->setModelViewProjectionMatrixInverse (&this->m_mvpInverse);

    // four corners at the layer's origin: the sprite's shader moves them apart along the camera's
    // axes by their texture coordinates
    const float corners[] = {
	0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f,
	0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f,
    };
    GLint previousVao = 0;
    glGetIntegerv (GL_VERTEX_ARRAY_BINDING, &previousVao);
    glGenVertexArrays (1, &this->m_vao);
    glBindVertexArray (this->m_vao);
    glGenBuffers (1, &this->m_vertices);
    glBindBuffer (GL_ARRAY_BUFFER, this->m_vertices);
    glBufferData (GL_ARRAY_BUFFER, sizeof (corners), corners, GL_STATIC_DRAW);
    if (const GLint position = glGetAttribLocation (this->m_pass->getProgramID (), "a_Position"); position >= 0) {
	glEnableVertexAttribArray (position);
	glVertexAttribPointer (position, 3, GL_FLOAT, GL_FALSE, 5 * sizeof (float), nullptr);
    }
    if (const GLint coord = glGetAttribLocation (this->m_pass->getProgramID (), "a_TexCoord"); coord >= 0) {
	glEnableVertexAttribArray (coord);
	glVertexAttribPointer (
	    coord, 2, GL_FLOAT, GL_FALSE, 5 * sizeof (float), reinterpret_cast<const void*> (3 * sizeof (float))
	);
    }
    glBindVertexArray (static_cast<GLuint> (previousVao));
    glBindBuffer (GL_ARRAY_BUFFER, 0);

    this->m_pass->setGeometryCallback (
	[this] () {
	    glGetIntegerv (GL_VERTEX_ARRAY_BINDING, &this->m_previousVao);
	    glBindVertexArray (this->m_vao);
	},
	[] () { glDrawArrays (GL_TRIANGLES, 0, 6); },
	[this] () { glBindVertexArray (static_cast<GLuint> (this->m_previousVao)); }
    );

    // the probe: the sprite's square, drawn without colour to count what the depth test lets through
    const char* vertex = "#version 330 core\n"
			 "uniform vec4 u_Corners[4];\n"
			 "void main () { gl_Position = u_Corners[gl_VertexID]; }\n";
    const char* fragment = "#version 330 core\n"
			   "out vec4 colour;\n"
			   "void main () { colour = vec4 (1.0); }\n";
    const auto compile = [] (const GLenum type, const char* source) {
	const GLuint shader = glCreateShader (type);
	glShaderSource (shader, 1, &source, nullptr);
	glCompileShader (shader);
	return shader;
    };
    const GLuint vertexShader = compile (GL_VERTEX_SHADER, vertex);
    const GLuint fragmentShader = compile (GL_FRAGMENT_SHADER, fragment);
    this->m_probeProgram = glCreateProgram ();
    glAttachShader (this->m_probeProgram, vertexShader);
    glAttachShader (this->m_probeProgram, fragmentShader);
    glLinkProgram (this->m_probeProgram);
    glDeleteShader (vertexShader);
    glDeleteShader (fragmentShader);
    glGenVertexArrays (1, &this->m_probeVao);
    glGenQueries (2, this->m_queries);
}

float CSprite::measureVisible () {
    const auto& scene = this->getScene ();
    const auto& camera = scene.getCamera ();
    const auto target = scene.getFBO ();
    if (target->getDepthbuffer () == GL_NONE) {
	// a 2D scene has no depth: nothing can hide the sprite
	return 1.0f;
    }

    // the square as the sprite's shader builds it, pushed to the far end of the depth range
    glm::vec4 corners[4];
    const glm::vec2 offsets[4] = { { -1.0f, -1.0f }, { 1.0f, -1.0f }, { -1.0f, 1.0f }, { 1.0f, 1.0f } };
    for (int i = 0; i < 4; i++) {
	const glm::vec3 local
	    = (*camera.getViewRight () * offsets[i].x + *camera.getViewUp () * offsets[i].y) * HalfSize;
	corners[i] = this->m_mvp * glm::vec4 (local, 1.0f);
	if (corners[i].w <= 0.0f) {
	    // behind the camera
	    return 0.0f;
	}
	corners[i].z = scene.usesReverseDepth () ? 1e-7f * corners[i].w : 0.999f * corners[i].w;
    }

    GLint previousVao = 0;
    glGetIntegerv (GL_VERTEX_ARRAY_BINDING, &previousVao);
    glBindFramebuffer (GL_FRAMEBUFFER, target->getFramebuffer ());
    glViewport (0, 0, target->getRealWidth (), target->getRealHeight ());
    glUseProgram (this->m_probeProgram);
    glUniform4fv (glGetUniformLocation (this->m_probeProgram, "u_Corners"), 4, &corners[0].x);
    glBindVertexArray (this->m_probeVao);
    glColorMask (GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glDepthMask (GL_FALSE);
    glDisable (GL_CULL_FACE);
    glDisable (GL_BLEND);
    glDepthFunc (scene.usesReverseDepth () ? GL_GREATER : GL_LESS);

    // once against the depth of what is drawn so far, once against nothing: the share is the ratio
    for (int pass = 0; pass < 2; pass++) {
	if (pass == 0) {
	    glEnable (GL_DEPTH_TEST);
	} else {
	    glDisable (GL_DEPTH_TEST);
	}
	glBeginQuery (GL_SAMPLES_PASSED, this->m_queries[pass]);
	glDrawArrays (GL_TRIANGLE_STRIP, 0, 4);
	glEndQuery (GL_SAMPLES_PASSED);
    }
    GLuint passed = 0, all = 0;
    glGetQueryObjectuiv (this->m_queries[0], GL_QUERY_RESULT, &passed);
    glGetQueryObjectuiv (this->m_queries[1], GL_QUERY_RESULT, &all);

    glColorMask (GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDisable (GL_DEPTH_TEST);
    glUseProgram (0);
    glBindVertexArray (static_cast<GLuint> (previousVao));
    return all > 0 ? glm::clamp (static_cast<float> (passed) / static_cast<float> (all), 0.0f, 1.0f) : 0.0f;
}

void CSprite::render () {
    if (!this->isEffectivelyVisible ()) {
	return;
    }

    const auto& scene = this->getScene ();
    this->m_modelMatrix = scene.getSceneToDraw (this->m_sprite) * scene.getWorldMatrix (this->m_sprite);
    this->m_viewProjection = scene.getCamera ().getProjection () * scene.getCamera ().getLookAt ();
    this->m_mvp = this->m_viewProjection * this->m_modelMatrix;
    this->m_mvpInverse = glm::inverse (this->m_mvp);

    this->m_alpha = this->measureVisible ();
    if (this->m_alpha <= 0.0f) {
	return;
    }
    this->m_pass->render ();
}
