#ifndef PODIUM_EMULATOR_INPUT_EVENT_H
#define PODIUM_EMULATOR_INPUT_EVENT_H

#include <functional>

namespace podium {
namespace emulator {

struct TouchPoint {
    double x = 0;
    double y = 0;
    int touch_id = 0;
};

enum class Button { Home, Power, VolumeUp, VolumeDown };

enum class TouchPhase { Began, Moved, Ended };

class InputEvent {
public:
    enum class Kind { Touch, Button };

    static InputEvent touch(TouchPhase phase, TouchPoint point) {
        InputEvent event;
        event.kind_ = Kind::Touch;
        event.phase_ = phase;
        event.point_ = point;
        return event;
    }
    static InputEvent button(Button button, bool pressed) {
        InputEvent event;
        event.kind_ = Kind::Button;
        event.button_ = button;
        event.pressed_ = pressed;
        return event;
    }

    Kind kind() const { return kind_; }
    TouchPhase phase() const { return phase_; }
    const TouchPoint& point() const { return point_; }
    Button button() const { return button_; }
    bool pressed() const { return pressed_; }

private:
    Kind kind_ = Kind::Button;
    TouchPhase phase_ = TouchPhase::Began;
    TouchPoint point_;
    Button button_ = Button::Home;
    bool pressed_ = false;
};

class InputController {
public:
    virtual ~InputController() {}
    virtual void send(const InputEvent& event) = 0;
};

class PassthroughInputController : public InputController {
public:
    void send(const InputEvent& event) override { last_event_ = event; has_event_ = true; }
    bool has_event() const { return has_event_; }
    const InputEvent& last_event() const { return last_event_; }

private:
    InputEvent last_event_;
    bool has_event_ = false;
};

} // namespace emulator
} // namespace podium

#endif
