#ifndef O5M_INPUT_H
#define O5M_INPUT_H

#include <bitset>
#include <cstdint>
#include <functional>
#include <unordered_map>
#include <vector>

#include "Events/O5MEvent.h"
#include "Events/O5MKeyboardEvent.h"
#include "Events/O5MMouseEvent.h"
#include "Platform/O5MWindow.h"
#include "Scene/O5MCameraComponent.h"

// Keyboard / mouse front end on top of O5MWindow + O5MEventBus.
class O5MInput {
public:
    using Key = O5MKeyboardEvent::E_KeyboardKey;
    using Action = std::function<void()>;
    static constexpr size_t kKeyCount = O5MKeyboardEvent::Key_Count;

    explicit O5MInput(O5MWindow& window);
    ~O5MInput(void);

    O5MInput(const O5MInput&) = delete;
    O5MInput& operator=(const O5MInput&) = delete;

    // Level query (the window owns the key state).
    [[nodiscard]] bool isDown(Key key) const;

    // Edge queries for the current frame, valid between beginFrame() and
    // endFrame(). Edges come from the event stream, so a press and a release
    // inside one frame still registers as a press.
    [[nodiscard]] bool pressed(Key key) const;
    [[nodiscard]] bool released(Key key) const;

    // Relative mouse motion (pixels, the cursor is captured by the window)
    // and scroll offset accumulated since beginFrame().
    [[nodiscard]] float mouseDeltaX(void) const { return m_mouseDX; }
    [[nodiscard]] float mouseDeltaY(void) const { return m_mouseDY; }
    [[nodiscard]] float scrollDelta(void) const { return m_scrollDelta; }

    // Runs `action` on every press of `key`, from inside the event dispatch
    // (i.e. during O5MWindow::pollEvents()).
    void bindKey(Key key, Action action);

    // Subscribes the camera to key / mouse-move / scroll events -- the wiring
    // the pre-framework apps did by hand. Movement is still integrated by
    // O5MCameraComponent::update(dt), i.e. through O5MWorld::update. The camera
    // must outlive the subscription.
    void attachCamera(O5MCameraComponent* camera);
    void detachCamera(void);

    // Call right after O5MWindow::pollEvents(): commits this frame's edges.
    void beginFrame(void);
    // Call at the end of the frame (clears the edge snapshots).
    void endFrame(void);

private:
    O5MWindow& m_window;
    O5MEventBus& m_bus;

    std::bitset<kKeyCount> m_pressEdges;          // accumulated between frames
    std::bitset<kKeyCount> m_releaseEdges;
    std::bitset<kKeyCount> m_pressedThisFrame;    // snapshot taken by beginFrame()
    std::bitset<kKeyCount> m_releasedThisFrame;
    float m_pendingMouseDX = 0.f;
    float m_pendingMouseDY = 0.f;
    float m_pendingScroll = 0.f;
    float m_mouseDX = 0.f;
    float m_mouseDY = 0.f;
    float m_scrollDelta = 0.f;

    std::unordered_map<Key, std::vector<Action>> m_bindings;
    O5MEventBus::Token m_keyToken = 0;
    O5MEventBus::Token m_moveToken = 0;
    O5MEventBus::Token m_scrollToken = 0;
    O5MEventBus::Token m_camKeyToken = 0;
    O5MEventBus::Token m_camMoveToken = 0;
    O5MEventBus::Token m_camScrollToken = 0;
    O5MCameraComponent* m_camera = nullptr;
};

#endif // !O5M_INPUT_H
