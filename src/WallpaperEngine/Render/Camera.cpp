#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include "Camera.h"

#include <cmath>

using namespace WallpaperEngine;
using namespace WallpaperEngine::Render;

Camera::Camera (Wallpapers::CScene& scene, const SceneData::Camera& camera) :
    m_width (0), m_height (0), m_camera (camera), m_scene (scene) {
    // Orthographic scenes are drawn in a space centred on the scene, so the view starts as the
    // identity. The "eye" stored in scene.json is where the editor's camera was left: reference
    // captures show it does not move a 2D scene.
    this->m_lookat = glm::mat4 (1.0f);
}

Camera::~Camera () = default;

const glm::vec3& Camera::getCenter () const { return this->m_camera.configuration.center; }

const glm::vec3& Camera::getEye () const { return this->m_camera.configuration.eye; }

const glm::vec3& Camera::getUp () const { return this->m_camera.configuration.up; }

const glm::mat4& Camera::getProjection () const { return this->m_projection; }

const glm::mat4& Camera::getLookAt () const { return this->m_lookat; }

bool Camera::isOrthogonal () const { return this->m_isOrthogonal; }

Wallpapers::CScene& Camera::getScene () const { return this->m_scene; }

float Camera::getWidth () const { return this->m_width; }

float Camera::getHeight () const { return this->m_height; }

float Camera::getFov () const { return this->m_camera.projection.fov->value->getFloat (); }

float Camera::getNearZ () const { return this->m_camera.projection.nearz->value->getFloat (); }

float Camera::getFarZ () const { return this->m_camera.projection.farz->value->getFloat (); }

void Camera::setOrthogonalProjection (const float width, const float height) {
    this->m_width = width;
    this->m_height = height;

    // the depth range of 2D scenes is fixed, whatever nearz and farz say
    this->m_baseProjection
	= glm::ortho<float> (-width / 2.0f, width / 2.0f, -height / 2.0f, height / 2.0f, -2000.0f, 2000.0f);
    this->m_projection = this->m_baseProjection;
    this->m_isOrthogonal = true;
}

glm::vec2 Camera::shakeOffset (
    const float time, const float speed, const float amplitude, const float roughness, const float sceneHeight
) {
    const float rough = std::pow (roughness, 3.0f);
    const float amp = sceneHeight * 0.1f * amplitude * 0.1f;
    const float phase = speed * speed * time;
    glm::vec2 direction = { std::cos (phase), std::sin (phase * 1.333f) };

    if (rough > 0.001f && rough != 1.0f) {
	const float length = glm::length (direction);
	if (length > 0.0f) {
	    direction *= std::pow (length, rough) / length;
	}
    }
    return direction * amp;
}

void Camera::update (const float time) {
    if (!this->m_isOrthogonal) {
	return;
    }

    // zoom magnifies about the centre of the scene, which is the origin of this space
    const float zoom = this->m_camera.zoom->value->getFloat ();
    this->m_projection
	= zoom == 1.0f ? this->m_baseProjection : glm::scale (this->m_baseProjection, glm::vec3 (zoom, zoom, 1.0f));

    // the camera moves by the pan, so the scene moves the other way; this space has y down
    this->m_lookat = glm::translate (glm::mat4 (1.0f), glm::vec3 (-this->m_pan.x, this->m_pan.y, 0.0f));
    if (this->m_camera.shake.enabled->value->getBool ()) {
	const glm::vec2 offset = shakeOffset (
	    time, this->m_camera.shake.speed->value->getFloat (), this->m_camera.shake.amplitude->value->getFloat (),
	    this->m_camera.shake.roughness->value->getFloat (), this->m_height
	);
	// the camera moves by `offset`, so the scene moves the other way; this space has y down
	this->m_lookat = glm::translate (this->m_lookat, glm::vec3 (-offset.x, offset.y, 0.0f));
    }
}
