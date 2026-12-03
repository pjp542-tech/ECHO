#include "buttons.h"
#include <cstdlib>

extern "C" ADC_HandleTypeDef hadc2;

void Buttons::begin()
{
    const bool pressed = HAL_GPIO_ReadPin(measurebtn_.port, measurebtn_.pin) == GPIO_PIN_RESET;
    state_ = {pressed, pressed, HAL_GetTick()};
    press_pending_ = false;
    ready_ = true;
}

Buttons::Events Buttons::poll()
{
    if (!ready_)
        return {};
    const uint32_t now = HAL_GetTick();
    const bool pressed = HAL_GPIO_ReadPin(measurebtn_.port, measurebtn_.pin) == GPIO_PIN_RESET;
    if (pressed != state_.candidate) {
        state_.candidate = pressed;
        state_.changed_ms = now;
    }
    if (state_.stable != pressed && now - state_.changed_ms >= debounce_ms) {
        state_.stable = pressed;
        if (pressed) {
            pressed_ms_ = state_.changed_ms;
            press_pending_ = true;
        } else if (press_pending_) {
            press_pending_ = false;
            const bool held = state_.changed_ms - pressed_ms_ >= hold_ms;
            return {!held, held};
        }
    }
    if (pressed && press_pending_ && now - pressed_ms_ >= hold_ms) {
        press_pending_ = false;
        return {false, true};
    }
    return {};
}

int Buttons::position(int adc_value)
{
    //Diode, Inductance, Capacitance, Resistance
    int arr[4] = {0, 1024, 2048, 3072}; // ADC thresholds for each menu choice
    int closest_index = 0;

    for (int i = 1; i < 4; i++) {
    if (std::abs(arr[i] - adc_value) < std::abs(arr[closest_index] - adc_value)) {
        closest_index = i;
    }
}
    return closest_index;
}


// A6/PA7
Buttons::SelectorResult Buttons::get_mode()
{
    SelectorResult result = {0, false};
    if (HAL_ADC_Start(&hadc2) != HAL_OK)
        return result;

    if (HAL_ADC_PollForConversion(&hadc2, 10) != HAL_OK) {
        HAL_ADC_Stop(&hadc2);
        return result;
    }
    
    int adc_value = HAL_ADC_GetValue(&hadc2);
    if (HAL_ADC_Stop(&hadc2) != HAL_OK)
        return result;
    int choice = position(adc_value);
    result.mode = choice;
    result.ADC_OK = true;

    return result;
}
