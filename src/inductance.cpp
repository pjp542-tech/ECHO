#include "inductance.h"
#include <cmath>
#include <limits>

namespace{
// CIRCUIT VALUES
const float capacitor = 0.00000001f; // 10 nF in farads
const float pi = 3.1415927f;

// At 10 MHz, the timer counts 10 times per microsecond.
const float ticksPerMicrosecond = 10.0f;
const float invalid = std::numeric_limits<float>::quiet_NaN();
}

InductanceMeter::InductanceMeter(HardwareManager &hardware)
    : hardwareManager(hardware), htim2(hardware.timer()){
}

// PIN FUNCTIONS

// Change PA4 between an output and a disconnected input.
void InductanceMeter::setPulseOutput(bool output){
    GPIO_InitTypeDef pin = {};

    pin.Pin = BoardPins::inductance_pulse.pin;
    pin.Pull = GPIO_NOPULL;
    pin.Speed = GPIO_SPEED_FREQ_LOW;

    if (output == true){
        pin.Mode = GPIO_MODE_OUTPUT_PP;
    }
    else{
        // Analogue mode leaves the pin high impedance.
        pin.Mode = GPIO_MODE_ANALOG;
    }

    HAL_GPIO_Init(BoardPins::inductance_pulse.port, &pin);
}

// Send a short pulse into the LC circuit.
bool InductanceMeter::sendPulse(){
    // Prepare HIGH before enabling the output.
    HardwareManager::write(BoardPins::inductance_pulse, GPIO_PIN_SET);
    setPulseOutput(true);
    const uint32_t start = __HAL_TIM_GET_COUNTER(&htim2);
    const uint32_t watchdogStart = HAL_GetTick();
    // 20 ticks at 10 MHz = 2 microseconds.
    while (static_cast<uint32_t>(__HAL_TIM_GET_COUNTER(&htim2) - start) < 20){
        // Release excitation even if the timer unexpectedly stops.
        if (HAL_GetTick() - watchdogStart >= 1){
            setPulseOutput(false);
            error = MeasurementResult::failure(MeasurementStatus::TimerError, "Excitation pulse timeout");
            return false;
        }
    }
    // Disconnect the output so the circuit can oscillate.
    setPulseOutput(false);
    return true;
}

// MEASUREMENT FUNCTIONS

// Wait for the comparator output to change from LOW to HIGH.
bool InductanceMeter::waitForEdge(){
    const uint32_t start = HAL_GetTick();

    while (__HAL_TIM_GET_FLAG(&htim2, TIM_FLAG_CC2) == RESET){
        // Stop waiting after 5 milliseconds.
        if (HAL_GetTick() - start >= 5){
            error = MeasurementResult::failure(MeasurementStatus::Timeout, "No captured edge in time");
            return false;
        }
    }
    return true;
}

// Return one oscillation period in microseconds.
// Record an error and return NaN if the measurement fails.
float InductanceMeter::measurePeriod()
{
    // Remove old captures from before/during the pulse.
    __HAL_TIM_CLEAR_FLAG(&htim2, TIM_FLAG_CC2 | TIM_FLAG_CC2OF);

    // Ignore the first edge after releasing the pulse.
    if (!waitForEdge()){
        return invalid;
    }
    // Reading CCR2 clears CC2IF; CC2OF indicates a lost capture.
    HAL_TIM_ReadCapturedValue(&htim2, TIM_CHANNEL_2);
    if (__HAL_TIM_GET_FLAG(&htim2, TIM_FLAG_CC2OF) != RESET){
        error = MeasurementResult::failure(MeasurementStatus::CaptureOverrun, "Timer capture overrun");
        return invalid;
    }

    // Record the next rising edge.
    if (!waitForEdge()){
        return invalid;
    }
    const uint32_t firstEdge = HAL_TIM_ReadCapturedValue(&htim2, TIM_CHANNEL_2);
    if (__HAL_TIM_GET_FLAG(&htim2, TIM_FLAG_CC2OF) != RESET){
        error = MeasurementResult::failure(MeasurementStatus::CaptureOverrun, "Timer capture overrun");
        return invalid;
    }
    // Record the following rising edge.
    if (!waitForEdge()){
        return invalid;
    }
    const uint32_t secondEdge = HAL_TIM_ReadCapturedValue(&htim2, TIM_CHANNEL_2);
    if (__HAL_TIM_GET_FLAG(&htim2, TIM_FLAG_CC2OF) != RESET){
        error = MeasurementResult::failure(MeasurementStatus::CaptureOverrun, "Timer capture overrun");
        return invalid;
    }
    const uint32_t elapsedTicks = secondEdge - firstEdge; // Handles 32-bit counter wrap.
    return elapsedTicks / ticksPerMicrosecond;
}

MeasurementResult InductanceMeter::read_measurement(){
    error = {};
    if (!active){
        return MeasurementResult::failure(MeasurementStatus::Inactive, "Inductance inactive");
    }
    if (!sendPulse()){
        return error;
    }
    const float period = measurePeriod() * 1.1f; // Add 10%.
    if (error.status != MeasurementStatus::NoReading){
        return error;
    }
    // Accept corrected periods from 5 to 100 microseconds, inclusive.
    if (!std::isfinite(period) || period < 5.0f || period > 100.0f){
        return MeasurementResult::failure(MeasurementStatus::InvalidReading, "Invalid captured period");
    }
    // Convert period in microseconds to frequency in Hz.
    const float frequency = 1000000.0f / period;
    // Calculate inductance in henries.
    const float inductance = 1.0f / (4.0f * pi * pi * frequency * frequency * capacitor);
    return MeasurementResult::success(inductance);
}

// STARTUP AND SHUTDOWN
InductanceMeter::Status InductanceMeter::activate(){
    if (active){ // Already active.
        return Status::Ok;
    }
    if (!hardwareManager.try_acquire(this)){ // Acquire shared hardware.
        return Status::HardwareUnavailable;
    }
    __HAL_RCC_GPIOA_CLK_ENABLE(); // Enable GPIOA.
    setPulseOutput(false); // Disconnect excitation.
    HardwareManager::write(BoardPins::inductance_pulse, GPIO_PIN_RESET);
    GPIO_InitTypeDef pin = {};

    pin.Pin = BoardPins::inductance_capture.pin;
    pin.Mode = GPIO_MODE_AF_PP;
    pin.Pull = GPIO_NOPULL;
    pin.Speed = GPIO_SPEED_FREQ_LOW;
    pin.Alternate = GPIO_AF1_TIM2; // Connect PA1 to TIM2.
    HAL_GPIO_Init(BoardPins::inductance_capture.port, &pin);
    TIM_IC_InitTypeDef capture = {};
    capture.ICPolarity = TIM_INPUTCHANNELPOLARITY_RISING; // Rising edges.
    capture.ICSelection = TIM_ICSELECTION_DIRECTTI;
    capture.ICPrescaler = TIM_ICPSC_DIV1; // Capture every edge.
    capture.ICFilter = 0; // No input filter.
    const bool configured =
        HAL_TIM_IC_ConfigChannel(&htim2, &capture, TIM_CHANNEL_2) == HAL_OK;
    if (!configured || HAL_TIM_IC_Start(&htim2, TIM_CHANNEL_2) != HAL_OK){
        HAL_TIM_IC_Stop(&htim2, TIM_CHANNEL_2); // Clean up failed startup.
        pin.Mode = GPIO_MODE_ANALOG;
        HAL_GPIO_Init(BoardPins::inductance_capture.port, &pin);
        hardwareManager.release(this);
        return configured ? Status::TimerStartFailed : Status::ChannelConfigurationFailed;
    }
    __HAL_TIM_CLEAR_FLAG(&htim2, TIM_FLAG_CC2 | TIM_FLAG_CC2OF); // Clear old capture flags.
    active = true;
    HAL_Delay(20);
    return Status::Ok;
}

void InductanceMeter::deactivate(){
    if (!active){ // Already inactive.
        return;
    }
    setPulseOutput(false); // Disconnect excitation.
    HardwareManager::write(BoardPins::inductance_pulse, GPIO_PIN_RESET);
    HAL_TIM_IC_Stop(&htim2, TIM_CHANNEL_2); // Stop capture.
    __HAL_TIM_CLEAR_FLAG(&htim2, TIM_FLAG_CC2 | TIM_FLAG_CC2OF); // Clear old capture flags.
    GPIO_InitTypeDef pin = {};

    pin.Pin = BoardPins::inductance_capture.pin;
    pin.Mode = GPIO_MODE_ANALOG; // Leave PA1 high impedance.
    pin.Pull = GPIO_NOPULL;
    HAL_GPIO_Init(BoardPins::inductance_capture.port, &pin);
    active = false;
    hardwareManager.release(this); // Release shared hardware.
}
