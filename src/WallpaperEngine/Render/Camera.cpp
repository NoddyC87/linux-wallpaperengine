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

glm::mat4 Camera::reversePerspective (const float fov, const float aspect, const float nearz, const float farz) {
    const float cot = 1.0f / std::tan (glm::radians (fov) * 0.5f);
    glm::mat4 projection (0.0f);
    projection[0][0] = cot / aspect;
    projection[1][1] = cot;
    projection[2][2] = nearz / (farz - nearz);
    projection[2][3] = -1.0f;
    projection[3][2] = nearz * farz / (farz - nearz);
    return projection;
}

void Camera::setPerspectiveProjection (const float width, const float height, const bool reverseDepth) {
    this->m_width = width;
    this->m_height = height;
    this->m_isOrthogonal = false;
    this->m_reverseDepth = reverseDepth;
    this->update (0.0f);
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
	glm::vec3 eye = this->m_camera.configuration.eye;
	glm::vec3 center = this->m_camera.configuration.center;
	glm::vec3 up = this->m_camera.configuration.up;

	if (this->m_camera.shake.enabled->value->getBool ()) {
	    const float rough = std::pow (this->m_camera.shake.roughness->value->getFloat (), 3.0f);
	    const float amplitude = this->m_camera.shake.amplitude->value->getFloat () * 0.1f;
	    const float speed = this->m_camera.shake.speed->value->getFloat ();
	    const float phase = speed * speed * time;
	    glm::vec3 direction = { std::cos (phase), std::sin (phase * 1.333f), std::sin (phase) };
	    if (rough > 0.001f && rough != 1.0f) {
		const float length = glm::length (direction);
		if (length > 0.0f) {
		    direction *= std::pow (length, rough) / length;
		}
	    }
	    eye += direction * amplitude;
	    center += direction * amplitude;
	}
	if (glm::length (center - eye) < 1e-6f) {
	    center = eye + glm::vec3 (0.0f, 0.0f, -1.0f);
	}
	if (glm::length (glm::cross (center - eye, up)) < 1e-6f) {
	    up = glm::vec3 (0.0f, 1.0f, 0.0f);
	}

	const float fov = glm::clamp (this->getFov (), 0.1f, 179.9f);
	const float aspect = this->m_height > 0.0f ? this->m_width / this->m_height : 1.0f;
	const float nearz = std::max (this->getNearZ (), 1e-4f);
	const float farz = std::max (this->getFarZ (), nearz + 1e-3f);

	this->m_baseProjection = this->m_reverseDepth ? reversePerspective (fov, aspect, nearz, farz)
						      : glm::perspective (glm::radians (fov), aspect, nearz, farz);
	// scenes are drawn with the top of the picture in the first row of the target
	this->m_baseProjection[1][1] = -this->m_baseProjection[1][1];
	this->m_projection = this->m_baseProjection;
	this->m_lookat = glm::lookAt (eye, center, up);

	this->m_eyePosition = eye;
	this->m_viewForward = glm::normalize (center - eye);
	this->m_viewRight = glm::normalize (glm::cross (this->m_viewForward, up));
	this->m_viewUp = glm::cross (this->m_viewRight, this->m_viewForward);
	this->m_viewProjection = this->m_projection * this->m_lookat;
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
    this->m_viewProjection = this->m_projection * this->m_lookat;
}
