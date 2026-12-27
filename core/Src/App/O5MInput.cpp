#include "App/O5MInput.h"

#include <stdexcept>
#include <utility>

O5MInput::O5MInput(O5MWindow& window) : m_window(window), m_bus(window.getEventBus()) {
    m_keyToken = m_bus.addEvent<O5MKeyboardEvent>([this](const O5MEvent& event) {
        const auto& key = static_cast<const O5MKeyboardEvent&>(event);
        const size_t index = static_cast<size_t>(key.getKey());
        if (index >= kKeyCount)
            return;
        switch (key.getEventType()) {
            case O5MKeyboardEvent::Pressed: {
                m_pressEdges.set(index);
                // Copy first: an action is free to call bindKey() again.
                const auto it = m_bindings.find(key.getKey());
                if (it != m_bindings.end()) {
                    const std::vector<Action> actions = it->second;
                    for (const auto& action : actions)
                        action();
                }
                break;
            }
            case O5MKeyboardEvent::Released:
                m_releaseEdges.set(index);
                break;
            default:
                break;
        }
    });
    m_moveToken = m_bus.addEvent<O5MMouseMovedEvent>([this](const O5MEvent& event) {
        const auto& moved = static_cast<const O5MMouseMovedEvent&>(event);
        m_pendingMouseDX += moved.getX();
        m_pendingMouseDY += moved.getY();
    });
    m_scrollToken = m_bus.addEvent<O5MMouseScrolledEvent>([this](const O5MEvent& event) {
        const auto& scrolled = static_cast<const O5MMouseScrolledEvent&>(event);
        m_pendingScroll += scrolled.getYOffset();
    });

    // ESC closes the window, as in every pre-framework app.
    bindKey(O5MKeyboardEvent::Key_Escape, [this] { m_window.requestClose(); });
}

O5MInput::~O5MInput(void) {
    detachCamera();
    m_bus.removeEvent<O5MKeyboardEvent>(m_keyToken);
    m_bus.removeEvent<O5MMouseMovedEvent>(m_moveToken);
    m_bus.removeEvent<O5MMouseScrolledEvent>(m_scrollToken);
}

bool O5MInput::isDown(const Key key) const {
    return m_window.isKeyDown(key);
}

bool O5MInput::pressed(const Key key) const {
    return m_pressedThisFrame.test(static_cast<size_t>(key));
}

bool O5MInput::released(const Key key) const {
    return m_releasedThisFrame.test(static_cast<size_t>(key));
}

void O5MInput::bindKey(const Key key, Action action) {
    if (!action)
        throw std::invalid_argument("O5MInput::bindKey: empty action");
    m_bindings[key].push_back(std::move(action));
}

void O5MInput::attachCamera(O5MCameraComponent* camera) {
    if (camera == m_camera)
        return;
    detachCamera();
    m_camera = camera;
    if (m_camera == nullptr)
        return;

    m_camKeyToken = m_bus.addEvent<O5MKeyboardEvent>([camera](const O5MEvent& event) {
        const auto& key = static_cast<const O5MKeyboardEvent&>(event);
        camera->processKey(key.getKey(), key.getEventType() == O5MKeyboardEvent::Pressed);
    });
    m_camMoveToken = m_bus.addEvent<O5MMouseMovedEvent>([camera](const O5MEvent& event) {
        const auto& moved = static_cast<const O5MMouseMovedEvent&>(event);
        camera->processMouseMovement(moved.getX(), moved.getY());
    });
    m_camScrollToken = m_bus.addEvent<O5MMouseScrolledEvent>([camera](const O5MEvent& event) {
        const auto& scrolled = static_cast<const O5MMouseScrolledEvent&>(event);
        camera->processMouseScroll(scrolled.getYOffset());
    });
}

void O5MInput::detachCamera(void) {
    if (m_camera == nullptr)
        return;
    m_camera = nullptr;
    m_bus.removeEvent<O5MKeyboardEvent>(m_camKeyToken);
    m_bus.removeEvent<O5MMouseMovedEvent>(m_camMoveToken);
    m_bus.removeEvent<O5MMouseScrolledEvent>(m_camScrollToken);
}

void O5MInput::beginFrame(void) {
    m_pressedThisFrame = m_pressEdges;
    m_releasedThisFrame = m_releaseEdges;
    m_pressEdges.reset();
    m_releaseEdges.reset();
    m_mouseDX = m_pendingMouseDX;
    m_mouseDY = m_pendingMouseDY;
    m_scrollDelta = m_pendingScroll;
    m_pendingMouseDX = 0.f;
    m_pendingMouseDY = 0.f;
    m_pendingScroll = 0.f;
}

void O5MInput::endFrame(void) {
    m_pressedThisFrame.reset();
    m_releasedThisFrame.reset();
    m_mouseDX = 0.f;
    m_mouseDY = 0.f;
    m_scrollDelta = 0.f;
}
