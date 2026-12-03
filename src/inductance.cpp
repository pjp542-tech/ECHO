//FIRST INDUCTANCE MEASUREMENT DRAFT
// TESTING: Recheck the original measurement routine in the integrated build.
#include "inductance.h" // INTEGRATION: Use the shared meter interface.
#include <cstdint>

// CIRCUIT VALUES
const float capacitor = 0.00000001f; // 10 nF in farads
const float pi = 3.1415927f;

// At 10 MHz, the timer counts 10 times per microsecond.
const float ticksPerMicrosecond = 10.0f;

// INTEGRATION: Use the timer supplied by HardwareManager in place of
// the standalone extern TIM2 handle. The original functions are class members.
InductanceMeter::InductanceMeter(HardwareManager &hardware)
    : hardwareManager(hardware), htim2(hardware.timer()){
}

// PIN FUNCTIONS

// Change PA4 between an output and a disconnected input.
void InductanceMeter::setPulseOutput(bool output){
    GPIO_InitTypeDef pin = {};

    // INTEGRATION: Get the pin and port from the shared board pin map.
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
void InductanceMeter::sendPulse(){
    // ERROR HANDLING: Use the HAL tick to detect a stalled TIM2.
    uint32_t watchdogStart = HAL_GetTick();

    // Prepare HIGH before enabling the output.
    // INTEGRATION: Use the shared board pin map for the original GPIO write.
    HAL_GPIO_WritePin(
        BoardPins::inductance_pulse.port,
        BoardPins::inductance_pulse.pin,
        GPIO_PIN_SET
    );
    setPulseOutput(true);

    uint32_t start = __HAL_TIM_GET_COUNTER(&htim2);
    uint32_t elapsed = 0;

    // 20 ticks at 10 MHz = 2 microseconds.
    while (elapsed < 20){
        elapsed = __HAL_TIM_GET_COUNTER(&htim2) - start;

        // ERROR HANDLING: Disconnect PA4 if TIM2 stalls. Allow for one
        // millisecond tick to roll over during a normal pulse.
        if (elapsed < 20 && HAL_GetTick() - watchdogStart >= 2){
            setPulseOutput(false);
            error = MeasurementResult::failure(
                MeasurementStatus::TimerError, "Excitation pulse timeout"
            );
            return;
        }
    }

    // Disconnect the output so the circuit can oscillate.
    setPulseOutput(false);
}


// MEASUREMENT FUNCTIONS

// Wait for the comparator output to change from LOW to HIGH.
bool InductanceMeter::waitForEdge(){
    uint32_t start = HAL_GetTick();

    while (__HAL_TIM_GET_FLAG(&htim2, TIM_FLAG_CC2) == RESET){
        // Stop waiting after 5 milliseconds.
        if (HAL_GetTick() - start >= 5){
            // ERROR HANDLING: Report the original timeout to the main system.
            error = MeasurementResult::failure(
                MeasurementStatus::Timeout, "No captured edge in time"
            );
            return false;
        }
    }
    return true;
}


// Return one oscillation period in microseconds.
// Return zero if the measurement fails.
float InductanceMeter::measurePeriod(){
    // Remove old captures from before/during the pulse.
    __HAL_TIM_CLEAR_FLAG(
        &htim2,
        TIM_FLAG_CC2 | TIM_FLAG_CC2OF
    );

    // Ignore the first edge after releasing the pulse.
    if (waitForEdge() == false){
        return 0.0f;
    }

    HAL_TIM_ReadCapturedValue(&htim2, TIM_CHANNEL_2);

    if (__HAL_TIM_GET_FLAG(&htim2, TIM_FLAG_CC2OF) != RESET){
        // ERROR HANDLING: Report the overrun detected by the original check.
        error = MeasurementResult::failure(
            MeasurementStatus::CaptureOverrun, "Timer capture overrun"
        );
        return 0.0f;
    }

    // Record the next rising edge.
    if (waitForEdge() == false){
        return 0.0f;
    }

    uint32_t firstEdge =
        HAL_TIM_ReadCapturedValue(&htim2, TIM_CHANNEL_2);

    if (__HAL_TIM_GET_FLAG(&htim2, TIM_FLAG_CC2OF) != RESET){
        // ERROR HANDLING: Report the overrun detected by the original check.
        error = MeasurementResult::failure(
            MeasurementStatus::CaptureOverrun, "Timer capture overrun"
        );
        return 0.0f;
    }

    // Record the following rising edge.
    if (waitForEdge() == false){
        return 0.0f;
    }

    uint32_t secondEdge =
        HAL_TIM_ReadCapturedValue(&htim2, TIM_CHANNEL_2);

    // Reject the reading if a captured edge was overwritten.
    if (__HAL_TIM_GET_FLAG(&htim2, TIM_FLAG_CC2OF) != RESET){
        // ERROR HANDLING: Report the overrun detected by the original check.
        error = MeasurementResult::failure(
            MeasurementStatus::CaptureOverrun, "Timer capture overrun"
        );
        return 0.0f;
    }

    uint32_t elapsedTicks = secondEdge - firstEdge;

    float period = elapsedTicks / ticksPerMicrosecond;

    return period;
}


// STARTUP
// INTEGRATION: Replaces setup(). The shared controller calls this on mode entry.
InductanceMeter::Status InductanceMeter::activate(){
    // INTEGRATION: Acquire the shared hardware once per activation.
    if (active){
        return Status::Ok;
    }
    if (!hardwareManager.try_acquire(this)){
        return Status::HardwareUnavailable;
    }

    __HAL_RCC_GPIOA_CLK_ENABLE();

    // Leave the excitation pin disconnected initially.
    setPulseOutput(false);

    // INTEGRATION: Clear the excitation output latch and restore the
    // capture pin, which HardwareManager leaves in analogue mode.
    HardwareManager::write(BoardPins::inductance_pulse, GPIO_PIN_RESET);

    GPIO_InitTypeDef pin = {};
    pin.Pin = BoardPins::inductance_capture.pin;
    pin.Mode = GPIO_MODE_AF_PP;
    pin.Pull = GPIO_NOPULL;
    pin.Speed = GPIO_SPEED_FREQ_LOW;
    pin.Alternate = GPIO_AF1_TIM2;
    HAL_GPIO_Init(BoardPins::inductance_capture.port, &pin);

    // INTEGRATION: Configure the shared TIM2 channel for rising-edge capture.
    TIM_IC_InitTypeDef capture = {};
    capture.ICPolarity = TIM_INPUTCHANNELPOLARITY_RISING;
    capture.ICSelection = TIM_ICSELECTION_DIRECTTI;
    capture.ICPrescaler = TIM_ICPSC_DIV1;
    capture.ICFilter = 0;
    const bool configured =
        HAL_TIM_IC_ConfigChannel(&htim2, &capture, TIM_CHANNEL_2) == HAL_OK;

    // Start the timer and its input capture.
    if (!configured || HAL_TIM_IC_Start(&htim2, TIM_CHANNEL_2) != HAL_OK){
        // ERROR HANDLING: Restore the idle state and return the startup error
        // to the shared controller in place of calling Error_Handler().
        HAL_TIM_IC_Stop(&htim2, TIM_CHANNEL_2);
        pin.Mode = GPIO_MODE_ANALOG;
        HAL_GPIO_Init(BoardPins::inductance_capture.port, &pin);
        hardwareManager.release(this);
        return configured ? Status::TimerStartFailed : Status::ChannelConfigurationFailed;
    }

    // INTEGRATION: Clear capture flags and record successful activation.
    __HAL_TIM_CLEAR_FLAG(&htim2, TIM_FLAG_CC2 | TIM_FLAG_CC2OF);
    active = true;

    HAL_Delay(20);
    return Status::Ok; // INTEGRATION: Confirm startup to the shared controller.
}


// MAIN PROGRAM
// INTEGRATION: Replaces loop(). The shared system schedules readings
// and handles averaging, LCD formatting and display.
MeasurementResult InductanceMeter::read_measurement(){
    // ERROR HANDLING: Start with a fresh error state and require active mode.
    error = {};
    if (active == false){
        return MeasurementResult::failure(
            MeasurementStatus::Inactive, "Inductance inactive"
        );
    }

    // INTEGRATION: Keep the original measured values local to each reading.
    float frequency = 0.0f;
    float inductance = 0.0f;

    sendPulse();

    // ERROR HANDLING: Pass the excitation failure back to the controller.
    if (error.status != MeasurementStatus::NoReading){
        return error;
    }

    float period = measurePeriod();

    // ERROR HANDLING: Pass back the specific timeout or capture overrun.
    if (error.status != MeasurementStatus::NoReading){
        return error;
    }

    // CALIBRATION: Apply the existing +10% period correction.
    period = period * 1.1f;

    // Acceptance window: 5 to 100 microseconds after correction.
    // This is a basic check, not proof of a valid measurement.
    if (period >= 5.0f && period <= 100.0f){
        // Convert period in microseconds to frequency in Hz.
        frequency = 1000000.0f / period;

        // Calculate inductance
        inductance = 1.0f / (4.0f * pi * pi * frequency * frequency * capacitor);

        // INTEGRATION: Return henries so MeterApp can format the LCD value.
        return MeasurementResult::success(inductance);
    }
    else{
        // ERROR HANDLING: Return the invalid-reading message for the LCD.
        return MeasurementResult::failure(
            MeasurementStatus::InvalidReading, "Invalid captured period"
        );
    }
}


// SHUTDOWN
// INTEGRATION: On mode exit, disconnect both pins and release shared hardware.
void InductanceMeter::deactivate(){
    if (!active){
        return;
    }

    setPulseOutput(false);
    HardwareManager::write(BoardPins::inductance_pulse, GPIO_PIN_RESET);
    HAL_TIM_IC_Stop(&htim2, TIM_CHANNEL_2);
    __HAL_TIM_CLEAR_FLAG(&htim2, TIM_FLAG_CC2 | TIM_FLAG_CC2OF);

    GPIO_InitTypeDef pin = {};
    pin.Pin = BoardPins::inductance_capture.pin;
    pin.Mode = GPIO_MODE_ANALOG;
    pin.Pull = GPIO_NOPULL;
    HAL_GPIO_Init(BoardPins::inductance_capture.port, &pin);

    active = false;
    hardwareManager.release(this);
}