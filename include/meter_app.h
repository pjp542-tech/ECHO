#ifndef ECHO_METER_APP_H
#define ECHO_METER_APP_H

#include "buttons.h"
#include "component_meter.h"
#include "lcd.h"

// Coordinates the menu and measurements, one step per update().
class MeterApp {
public:
    explicit MeterApp(HardwareManager& hardware);
    // Initialise peripherals without selecting a meter; the menu will select one later.
    bool begin();
    void update();
    

private:
    // Highlight the zero-based menu choice on the corresponding LCD row.
    void menu();
    void change_row(int row);
    void selected_meter(int choice);
    void get_measurement();
    void display_error(ComponentMeter::Result result);
    // Accumulate one fresh reading when available; stop on the first error.
    void avg_measurement();
    void display_result(const char* text);
    // Format as "4.70 k" or "22.00 n"; append the unit directly after the prefix.
    // Returned text remains valid until the next call, which overwrites it.
    const char* sanatise_result(float result);
    ComponentMeter component_meter_;
    Buttons buttons_;
    I2C_LCD_HandleTypeDef lcd_;
    enum class State { Menu, Ready, Measuring, Error };
    State state_ = State::Menu;
    int current_row_ = 0;
    int candidate_row_ = -1;
    uint32_t candidate_since_ms_ = 0;
    static constexpr uint32_t selector_settle_ms = 30;
    unsigned sample_count_ = 0;
    double sample_sum_ = 0.0;
    static constexpr unsigned num_samples = 10;
};

#endif
