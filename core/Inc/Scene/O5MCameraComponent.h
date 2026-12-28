#ifndef __O5MCAMERACOMPONENT__H
#define __O5MCAMERACOMPONENT__H

#include <bitset>
#include <cmath>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include "Events/O5MKeyboardEvent.h"
#include "Scene/O5MComponent.h"

class O5MCameraComponent : public O5MComponent {
public:
    enum EO5MCameraProjection {
        O5MCAMERA_PROJECTION_PERSPECTIVE,
        O5MCAMERA_PROJECTION_ORTHOGRAPHIC
    };
private:
    EO5MCameraProjection projectionType = O5MCAMERA_PROJECTION_PERSPECTIVE;

    float zoom = 1.0f;
    float m_fieldOfView = 120;
    float m_aspectRatio = 16.0f / 9.0f; //16:9
    float m_nearPlane = 0.1f;
    float m_farPlane = 1000.0f;
    float m_moveSpeed = 5.0f;
    
    float m_yaw;
    float m_pitch;
    
    glm::vec3 m_position;
    glm::vec3 m_front;
    glm::vec3 m_up;
    glm::vec3 m_right;
    glm::vec3 m_worldUp = glm::vec3(0.0f, 1.0f, 0.0f);

    glm::mat4 m_viewMatrix = glm::mat4(1.0f);
    glm::mat4 m_projectionMatrix = glm::mat4(1.0f);
    bool projectionDirty = true;

    std::bitset<O5MKeyboardEvent::Key_Count> m_keyDown;
public:
    enum ECameraMovement {
        FORWARD,
        BACKWARD,
        LEFT,
        RIGHT
    };

    void setAspectRatio(float aspect);
    void setPerspective(float fov, float aspect, float near, float far);
    void setMoveSpeed(float speed) { m_moveSpeed = speed; }

    float getNearPlane(void) const { return m_nearPlane; }
    float getFarPlane(void) const { return m_farPlane; }
    float getMoveSpeed(void) const { return m_moveSpeed; }

    glm::mat4 getViewMatrix(void);
    glm::mat4 getProjectionMatrix(void);

   void updateCameraVectors(void);
   void move(ECameraMovement direction, float deltaTime);

    void processKey(O5MKeyboardEvent::E_KeyboardKey key, bool isDown);
    void processMouseMovement(float xOffset, float yOffset); 
    void processMouseScroll(float yOffset);

    // Unattended camera placement: position, yaw and pitch in degrees (same
    // convention as mouse look: yaw -90 looks along -Z, positive pitch looks
    // up). Useful for scripted captures and debug views.
    void setPose(const glm::vec3& position, float yawDegrees, float pitchDegrees);
    // Places the camera at `eye` and aims it at `target` (world up = +Y).
    void lookAt(const glm::vec3& eye, const glm::vec3& target);
private:
    void onInitializing(void) override;
    void update(float deltaTime) override;
};

#endif // !__O5MCAMERACOMPONENT__H
