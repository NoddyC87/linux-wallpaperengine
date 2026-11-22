// Models that scripts build (`thisScene.createModelData`): the shapes are kept as the script gave
// them, turned into meshes like the ones compiled models hold, and handed to the layers showing them.
#include "SceneBindings.h"

#include "WallpaperEngine/Data/Model/Object.h"
#include "WallpaperEngine/Data/Model/Project.h"
#include "WallpaperEngine/Data/Parsers/MdlParser.h"
#include "WallpaperEngine/Data/Parsers/ObjectParser.h"
#include "WallpaperEngine/Render/Objects/CModel.h"
#include "WallpaperEngine/Render/Wallpapers/CScene.h"

using namespace WallpaperEngine;
using namespace WallpaperEngine::Scripting;
using namespace WallpaperEngine::Data::Model;
using namespace WallpaperEngine::Data::Parsers;

std::string SceneBindings::changeModelData (const ModelDataChange& change) {
    using Kind = ModelDataChange::Kind;
    // the scene data is ours to change
    auto& project = const_cast<Project&> (this->m_scene.getScene ().project);

    if (change.kind == Kind::Destroy) {
	// layers showing the model keep their copy of it
	this->m_models.erase (change.model);
	project.scriptModels.erase (change.model);
	return {};
    }
    if (change.kind != Kind::Shape && !this->m_models.contains (change.model)) {
	return "This model data was destroyed";
    }
    ScriptModel& model = this->m_models[change.model];
    // the mesh of a shape; false when its numbers do not make one
    const auto meshOf = [] (const ScriptShape& shape, MdlMesh& mesh) {
	mesh = {};
	mesh.materials = { shape.material };
	return MdlParser::fromBuffers (shape.vertices, shape.indices, shape.format, mesh);
    };

    // the layers showing the model, and what draws them
    const auto eachLayer = [this, &change] (const std::function<void (ModelLayer&, Render::Objects::CModel*)>& visit) {
	for (const auto& object : this->m_scene.getScene ().objects) {
	    if (!object->is<ModelLayer> () || object->as<ModelLayer> ()->filename != change.model) {
		continue;
	    }
	    auto* drawn = const_cast<Render::CObject*> (this->m_scene.getObject (object->id));
	    visit (
		*const_cast<ModelLayer*> (object->as<ModelLayer> ()),
		drawn != nullptr && drawn->is<Render::Objects::CModel> () ? drawn->as<Render::Objects::CModel> ()
									  : nullptr
	    );
	}
    };

    switch (change.kind) {
	case Kind::Bounds:
	    model.hasBounds = true;
	    model.boundsMin = change.boundsMin;
	    model.boundsMax = change.boundsMax;
	    return {};
	case Kind::Remove:
	    if (change.shape >= 0 && static_cast<size_t> (change.shape) < model.shapes.size ()) {
		model.shapes[change.shape] = {};
	    }
	    return {};
	case Kind::Commit:
	    {
		MdlFile file;
		file.hasBounds = model.hasBounds;
		file.boundsMin = model.boundsMin;
		file.boundsMax = model.boundsMax;
		for (const auto& shape : model.shapes) {
		    if (MdlMesh mesh; shape.present && meshOf (shape, mesh)) {
			file.meshes.push_back (std::move (mesh));
		    }
		}
		eachLayer ([&] (ModelLayer& layer, Render::Objects::CModel* drawn) {
		    // what scripts hold of the old materials goes with them
		    for (auto it = this->m_materials.begin (); it != this->m_materials.end ();) {
			if (it->first.first == static_cast<const void*> (this->m_scene.getObject (layer.id))) {
			    this->m_engine->removeTarget (it->second);
			    it = this->m_materials.erase (it);
			} else {
			    ++it;
			}
		    }
		    if (drawn != nullptr) {
			drawn->release ();
		    }
		    layer.mesh = file;
		    ObjectParser::loadModelMaterials (project, layer);
		    if (drawn != nullptr) {
			drawn->rebuild ();
		    }
		});
		project.scriptModels[change.model] = std::move (file);
		return {};
	    }
	default:
	    break;
    }

    // a shape: new, replaced, or with new numbers
    if (change.shape < 0 || change.shape > 4096) {
	return "Model data: no such shape";
    }
    const auto index = static_cast<size_t> (change.shape);
    const bool apply = change.kind == Kind::Apply;
    if (apply && (index >= model.shapes.size () || !model.shapes[index].present)) {
	return "Model data: no such shape";
    }
    if (index >= model.shapes.size ()) {
	model.shapes.resize (index + 1);
    }
    ScriptShape shape = model.shapes[index];
    if (apply) {
	if ((change.hasVertices && !shape.dynamicVertices) || (change.hasIndices && !shape.dynamicIndices)) {
	    return "Model data not created as dynamic";
	}
	if (change.hasVertices && change.vertices.size () > shape.vertices.size ()) {
	    return "Vertex buffer size cannot increase";
	}
	if (change.hasIndices && change.indices.size () > shape.indices.size ()) {
	    return "Index buffer size cannot increase";
	}
    } else {
	if (!shape.present && !change.hasVertices) {
	    return "Model data: a shape needs a vertex buffer";
	}
	if (change.hasFormat) {
	    shape.format = change.format;
	}
	if (change.hasMaterial) {
	    shape.material = change.material;
	}
	if (change.kind == Kind::Shape || !shape.present) {
	    shape.dynamicVertices = change.dynamicVertices;
	    shape.dynamicIndices = change.dynamicIndices;
	} else {
	    shape.dynamicVertices = shape.dynamicVertices || change.dynamicVertices;
	    shape.dynamicIndices = shape.dynamicIndices || change.dynamicIndices;
	}
    }
    if (change.hasVertices) {
	shape.vertices.assign (change.vertices.begin (), change.vertices.end ());
    }
    if (change.hasIndices) {
	shape.indices = change.indices;
    }
    shape.present = true;

    MdlMesh mesh;
    if (!meshOf (shape, mesh)) {
	return "Model data: the buffers do not fit the vertex format";
    }
    model.shapes[index] = std::move (shape);
    if (!apply) {
	// layers follow when all shapes are in ("commit")
	return {};
    }

    // which mesh the shape is: shapes that are not there have none
    size_t meshIndex = 0;
    for (size_t i = 0; i < index; i++) {
	meshIndex += model.shapes[i].present ? 1 : 0;
    }
    if (const auto file = project.scriptModels.find (change.model);
	file != project.scriptModels.end () && meshIndex < file->second.meshes.size ()) {
	file->second.meshes[meshIndex] = mesh;
    }
    eachLayer ([&] (ModelLayer& layer, Render::Objects::CModel* drawn) {
	if (meshIndex >= layer.mesh.meshes.size ()) {
	    return;
	}
	layer.mesh.meshes[meshIndex] = mesh;
	if (drawn != nullptr) {
	    drawn->meshChanged (meshIndex, change.hasVertices, change.hasIndices);
	}
    });
    return {};
}
