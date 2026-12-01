#ifndef ECHO_INDUCTANCE_H
#define ECHO_INDUCTANCE_H

#include "hardware_manager.h"
#include "measurement.h"
#include <cstdint>

// INTEGRATION: The shared controller uses this class to select and read
// inductance mode. It owns TIM2 CH2, PA1 and PA4 while active.
class InductanceMeter{
public:
    // ERROR HANDLING: Report why inductance mode could not start.
    enum class Status{
        Ok,
        HardwareUnavailable,
        ChannelConfigurationFailed,
        TimerStartFailed
    };

    // INTEGRATION: Store the shared hardware references on construction.
    explicit InductanceMeter(HardwareManager &hardware);
    InductanceMeter(const InductanceMeter&) = delete;
    InductanceMeter& operator=(const InductanceMeter&) = delete;

    // INTEGRATION: Replaces setup(). It requires a 10 MHz, 32-bit TIM2 up-counter.
    Status activate();

    // INTEGRATION: Replaces loop(). Returns one reading in henries or an error.
    MeasurementResult read_measurement();

    // INTEGRATION: Release the pins and timer when leaving inductance mode.
    void deactivate();

private:
    // INTEGRATION: The original functions are private members of this meter.
    void setPulseOutput(bool output);
    void sendPulse();
    bool waitForEdge();
    float measurePeriod();

    // INTEGRATION: Use the shared manager's timer instead of a global handle.
    HardwareManager &hardwareManager;
    TIM_HandleTypeDef &htim2;
    bool active = false;

    // ERROR HANDLING: Carry the specific failure back to read_measurement().
    MeasurementResult error;
};

#endif