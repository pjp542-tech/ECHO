#include "diode.h"
#include <cmath>

namespace {
constexpr float vcc_volts = 3.30f;
constexpr float high_current_ohms = 2000.0f; // R1 + R2
constexpr float low_current_ohms = 11000.0f; // R3 + R2
constexpr float short_threshold_v = 0.10f;
constexpr float open_threshold_v = 2.95f;
constexpr int sample_count = 8;
constexpr uint32_t sampling_time = ADC_SAMPLETIME_640CYCLES_5;

MeasurementResult adc_failure(MeasurementStatus status)
{
    return MeasurementResult::failure(status, status == MeasurementStatus::Timeout
        ? "Diode ADC timeout" : "Diode ADC read failed");
}
}

DiodeMeter::DiodeMeter(HardwareManager& hardware)
    : hardware_(hardware), adc_(hardware.adc())
{
}

DiodeMeter::Status DiodeMeter::activate()
{
    if (active_) return Status::Ok;
    if (!hardware_.try_acquire(this)) return Status::HardwareUnavailable;
    if (!hardware_.configure_adc(BoardPins::diode_sense_a, BoardPins::diode_channel_a, sampling_time) ||
        !hardware_.configure_adc(BoardPins::rc_sense, BoardPins::rc_channel, sampling_time)) {
        hardware_.release(this);
        return Status::ChannelConfigurationFailed;
    }
    HardwareManager::write(BoardPins::diode_drive_b, GPIO_PIN_RESET);
    HardwareManager::configure_pin(BoardPins::diode_drive_b, GPIO_MODE_OUTPUT_PP);
    active_ = true;
    return Status::Ok;
}

void DiodeMeter::deactivate()
{
    if (!active_) return;
    HAL_ADC_Stop(&adc_);
    // Both A paths are already high impedance between acquisitions.
    HardwareManager::configure_pin(BoardPins::diode_drive_b, GPIO_MODE_ANALOG);
    active_ = false;
    hardware_.release(this);
}

MeasurementStatus DiodeMeter::read_volts(Pin pin, uint32_t channel, float& volts)
{
    if (!hardware_.configure_adc(pin, channel, sampling_time))
        return MeasurementStatus::AdcError;
    uint32_t sum = 0;
    for (int i = 0; i < sample_count; ++i) {
        if (HAL_ADC_Start(&adc_) != HAL_OK)
            return MeasurementStatus::AdcError;
        const auto status = HAL_ADC_PollForConversion(&adc_, 100);
        if (status == HAL_OK) sum += HAL_ADC_GetValue(&adc_);
        if (HAL_ADC_Stop(&adc_) != HAL_OK) return MeasurementStatus::AdcError;
        if (status == HAL_TIMEOUT) return MeasurementStatus::Timeout;
        if (status != HAL_OK) return MeasurementStatus::AdcError;
    }
    volts = sum * (vcc_volts / (sample_count * 4095.0f));
    return MeasurementStatus::Ok;
}

MeasurementStatus DiodeMeter::measure_direction(Pin drive_a, bool a_high, float& drop)
{
    // The previous acquisition released its A pin before returning.
    HardwareManager::write(drive_a, a_high ? GPIO_PIN_SET : GPIO_PIN_RESET);
    HardwareManager::configure_pin(drive_a, GPIO_MODE_OUTPUT_PP);
    HardwareManager::write(BoardPins::diode_drive_b, a_high ? GPIO_PIN_RESET : GPIO_PIN_SET);
    HAL_Delay(5);
    float va, vb;
    auto status = read_volts(BoardPins::diode_sense_a, BoardPins::diode_channel_a, va);
    if (status == MeasurementStatus::Ok)
        status = read_volts(BoardPins::rc_sense, BoardPins::rc_channel, vb);
    HardwareManager::configure_pin(drive_a, GPIO_MODE_ANALOG);
    HardwareManager::write(BoardPins::diode_drive_b, GPIO_PIN_RESET);
    if (status == MeasurementStatus::Ok)
        drop = std::fmax(0.0f, a_high ? va - vb : vb - va);
    return status;
}

MeasurementResult DiodeMeter::read_measurement(Details* details)
{
    Details reading{};
    if (details) *details = reading;
    if (!active_)
        return MeasurementResult::failure(MeasurementStatus::Inactive, "Diode meter inactive");
    float ab, ba;
    auto status = measure_direction(BoardPins::diode_drive_a, true, ab);
    if (status == MeasurementStatus::Ok) status = measure_direction(BoardPins::diode_drive_a, false, ba);
    if (status != MeasurementStatus::Ok)
        return adc_failure(status);

    const bool open_ab = ab > open_threshold_v;
    const bool open_ba = ba > open_threshold_v;
    const float vf = std::fmin(ab, ba);
    if (open_ab && open_ba) reading.state = ResultState::OpenCircuit;
    else if (ab < short_threshold_v && ba < short_threshold_v) reading.state = ResultState::ShortCircuit;
    else if (open_ab != open_ba && vf >= short_threshold_v) {
        float low_current_vf;
        status = measure_direction(BoardPins::diode_drive_a2, open_ba, low_current_vf);
        if (status != MeasurementStatus::Ok) return adc_failure(status);
        reading.ideality_factor = calculate_ideality_factor(low_current_vf, low_current_ohms,
                                                            vf, high_current_ohms, vcc_volts);
        reading.state = open_ba ? ResultState::GoodForward : ResultState::GoodReverse;
        reading.forward_current_ma = (vcc_volts - vf) * 1000.0f / high_current_ohms;
        if (details) *details = reading;
        return MeasurementResult::success(vf);
    } else reading.state = ResultState::FaultyLeaky;

    if (details) *details = reading;
    const char* message = "Leaky or resistive";
    if (reading.state == ResultState::OpenCircuit) message = "Open circuit";
    if (reading.state == ResultState::ShortCircuit) message = "Short circuit";
    return MeasurementResult::failure(MeasurementStatus::OutOfRange, message);
}

// Computes diode ideality factor n from two forward-bias measurements.
// Requires r_eff1 > r_eff2 so that I2 > I1 and v2 > v1.
// Returns NAN if the reading is invalid or saturated.
float DiodeMeter::calculate_ideality_factor(float v1, float r_eff1,
                                float v2, float r_eff2,
                                float vcc,
                                float temp_c)
{
    constexpr float k_boltzmann = 1.380649e-23f;
    constexpr float q_electron = 1.602176634e-19f;
    const float invalid = std::numeric_limits<float>::quiet_NaN();

    if (!(r_eff1 > r_eff2 && r_eff2 > 0.0f && temp_c > -273.15f) ||
        v1 <= 0.05f || v2 <= v1 || v1 >= vcc || v2 >= vcc)
        return invalid;

    const float i1 = (vcc - v1) / r_eff1;
    const float i2 = (vcc - v2) / r_eff2;
    if (i1 <= 0.0f || i2 <= i1)
        return invalid;

    const float temp_k = temp_c + 273.15f;
    const float v_thermal = (k_boltzmann * temp_k) / q_electron;

    return (v2 - v1) / (v_thermal * std::log(i2 / i1));
}
