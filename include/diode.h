#ifndef ECHO_DIODE_H
#define ECHO_DIODE_H

#include "hardware_manager.h"
#include "measurement.h"

class DiodeMeter {
public:
    enum class Status { Ok, HardwareUnavailable, ChannelConfigurationFailed };
    enum class ResultState { NoReading, GoodForward, GoodReverse, OpenCircuit, ShortCircuit, FaultyLeaky };
    struct Details {
        ResultState state = ResultState::NoReading;
        float forward_current_ma = std::numeric_limits<float>::quiet_NaN();
        float ideality_factor = std::numeric_limits<float>::quiet_NaN(); // Two-point estimate at 22 C.
        float drop_ab_volts = std::numeric_limits<float>::quiet_NaN();
        float drop_ba_volts = std::numeric_limits<float>::quiet_NaN();
    };

    explicit DiodeMeter(HardwareManager& hardware);
    DiodeMeter(const DiodeMeter&) = delete;
    DiodeMeter& operator=(const DiodeMeter&) = delete;
    Status activate();
    // Returns forward voltage in volts. GoodForward means the anode is at A.
    MeasurementResult read_measurement(Details* details = nullptr);
    void deactivate();
    // Requires two independently measured forward drops at different series resistances.
    static float calculate_ideality_factor(float v1, float r_eff1, float v2, float r_eff2,
                                           float vcc = 3.30f, float temp_c = 22.0f);

private:
    MeasurementResult measure_once(Details* details);
    MeasurementStatus read_volts(Pin pin, uint32_t channel, float& volts);
    MeasurementStatus measure_direction(Pin drive_a, bool a_high, float& drop);
    HardwareManager& hardware_;
    ADC_HandleTypeDef& adc_;
    bool active_ = false;
};

#endif
