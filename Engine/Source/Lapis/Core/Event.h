#pragma once
// Window / input events delivered from the platform layer to the application.
//
//     EventDispatcher d(e);
//     d.Dispatch<WindowResizeEvent>([](WindowResizeEvent& e) { ...; return false; });

#include <functional>
#include <string>

#include "Lapis/Core/Base.h"
#include "Lapis/Core/Log.h"

namespace Lapis {

enum class EventType {
    None = 0,
    WindowClose, WindowResize, WindowFocus,
    KeyPressed, KeyReleased, KeyTyped,
    MouseButtonPressed, MouseButtonReleased, MouseMoved, MouseScrolled
};

class Event {
public:
    virtual ~Event() = default;
    virtual EventType   GetType() const = 0;
    virtual const char* GetName() const = 0;
    virtual std::string ToString() const { return GetName(); }

    bool Handled = false;
};

constexpr const char* EventTypeName(EventType t) {
    switch (t) {
        case EventType::WindowClose: return "WindowClose";
        case EventType::WindowResize: return "WindowResize";
        case EventType::WindowFocus: return "WindowFocus";
        case EventType::KeyPressed: return "KeyPressed";
        case EventType::KeyReleased: return "KeyReleased";
        case EventType::KeyTyped: return "KeyTyped";
        case EventType::MouseButtonPressed: return "MouseButtonPressed";
        case EventType::MouseButtonReleased: return "MouseButtonReleased";
        case EventType::MouseMoved: return "MouseMoved";
        case EventType::MouseScrolled: return "MouseScrolled";
        case EventType::None: break;
    }
    return "None";
}

// Base for concrete events: provides the type id and name (no macros).
template <EventType Type>
class EventOf : public Event {
public:
    static constexpr EventType StaticType() { return Type; }
    EventType GetType() const override { return Type; }
    const char* GetName() const override { return EventTypeName(Type); }
};

class WindowCloseEvent : public EventOf<EventType::WindowClose> {
public:
};

class WindowResizeEvent : public EventOf<EventType::WindowResize> {
public:
    WindowResizeEvent(u32 width, u32 height) : Width(width), Height(height) {}
    std::string ToString() const override { return Format("WindowResize {}x{}", Width, Height); }
    u32 Width, Height;
};

class WindowFocusEvent : public EventOf<EventType::WindowFocus> {
public:
    explicit WindowFocusEvent(bool focused) : Focused(focused) {}
    bool Focused;
};

class KeyPressedEvent : public EventOf<EventType::KeyPressed> {
public:
    KeyPressedEvent(int key, bool repeat) : Key(key), Repeat(repeat) {}
    std::string ToString() const override { return Format("KeyPressed {} (repeat={})", Key, Repeat); }
    int  Key;
    bool Repeat;
};

class KeyReleasedEvent : public EventOf<EventType::KeyReleased> {
public:
    explicit KeyReleasedEvent(int key) : Key(key) {}
    int Key;
};

class KeyTypedEvent : public EventOf<EventType::KeyTyped> {
public:
    explicit KeyTypedEvent(u32 codepoint) : Codepoint(codepoint) {}
    u32 Codepoint;
};

class MouseButtonPressedEvent : public EventOf<EventType::MouseButtonPressed> {
public:
    explicit MouseButtonPressedEvent(int button) : Button(button) {}
    int Button;
};

class MouseButtonReleasedEvent : public EventOf<EventType::MouseButtonReleased> {
public:
    explicit MouseButtonReleasedEvent(int button) : Button(button) {}
    int Button;
};

class MouseMovedEvent : public EventOf<EventType::MouseMoved> {
public:
    MouseMovedEvent(float x, float y) : X(x), Y(y) {}
    float X, Y;
};

class MouseScrolledEvent : public EventOf<EventType::MouseScrolled> {
public:
    MouseScrolledEvent(float dx, float dy) : DeltaX(dx), DeltaY(dy) {}
    float DeltaX, DeltaY;
};

class EventDispatcher {
public:
    explicit EventDispatcher(Event& event) : m_Event(event) {}

    // Calls fn if the event is of type T. fn returns true to mark it handled.
    template <typename T, typename F>
    bool Dispatch(const F& fn) {
        if (m_Event.GetType() != T::StaticType()) return false;
        m_Event.Handled |= fn(static_cast<T&>(m_Event));
        return true;
    }

private:
    Event& m_Event;
};

using EventCallback = std::function<void(Event&)>;

} // namespace Lapis
