#ifndef ECHO_BUTTONS_H
#define ECHO_BUTTONS_H

#include "hardware_manager.h"

class Buttons {
public:
    struct Events { bool measurebtn_pressed = false; bool measurebtn_held = false; };
    struct SelectorResult { int mode = 0; bool ADC_OK = false; };

    explicit Buttons(Pin measurebtn) : measurebtn_(measurebtn) {}
    void begin();
    Events poll();

    SelectorResult get_mode();

private:
    struct State {
        bool candidate = false;
        bool stable = false;
        uint32_t changed_ms = 0;
    };

    Pin measurebtn_;
    State state_;
    bool press_pending_ = false;
    uint32_t pressed_ms_ = 0;
    static constexpr uint32_t hold_ms = 800;
    bool ready_ = false;
    static constexpr uint32_t debounce_ms = 30;
    int position(int adc_value);

};
#endif
