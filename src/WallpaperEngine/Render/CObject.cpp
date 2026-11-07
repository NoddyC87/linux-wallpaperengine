#include "CObject.h"

#include <optional>
#include <utility>

using namespace WallpaperEngine;
using namespace WallpaperEngine::Render;
using namespace WallpaperEngine::Render::Wallpapers;

CObject::CObject (Wallpapers::CScene& scene, const Object& object) :
    Helpers::ContextAware (scene), m_scene (scene), m_object (object) { }

void CObject::setup () { }
void CObject::render () { }

Wallpapers::CScene& CObject::getScene () const { return this->m_scene; }

const AssetLocator& CObject::getAssetLocator () const { return this->getScene ().getAssetLocator (); }

int CObject::getId () const { return this->m_object.id; }

const Object& CObject::getObject () const { return this->m_object; }

bool CObject::isOwnVisible () const {
    return this->m_object.groupVisible == nullptr || this->m_object.groupVisible->value->getBool ();
}

bool CObject::isEffectivelyVisible () const {
    if (!this->isOwnVisible ()) {
	return false;
    }

    std::optional<int> parent = this->m_object.parent;
    // depth guard against malformed scenes with parent cycles
    for (int depth = 0; parent.has_value () && depth < 64; depth++) {
	const CObject* object = this->m_scene.getObject (*parent);

	if (object == nullptr) {
	    break;
	}
	if (!object->isOwnVisible ()) {
	    return false;
	}

	parent = object->getObject ().parent;
    }

    return true;
}