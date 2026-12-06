#include "diode.h"
#include <cmath>

namespace {
constexpr float vcc_volts = 3.30f;
constexpr float high_current_ohms = 2000.0f; // R1 + R2
constexpr float low_current_ohms = 11000.0f; // R3 + R2
constexpr float short_threshold_v = 0.10f;
constexpr float open_threshold_v = 2.95f;
constexpr int sample_count = 8;
constexpr int max_ideality_retries = 2;
constexpr uint32_t sampling_time = ADC_SAMPLETIME_640CYCLES_5;

MeasurementResult adc_failure(MeasurementStatus status)
{
    if (status == MeasurementStatus::Timeout) {
        return MeasurementResult::failure(status, "Diode ADC timeout");
    }
    return MeasurementResult::failure(status, "Diode ADC read failed");
}

MeasurementResult diode_fault(DiodeMeter::Details* details, DiodeMeter::ResultState state,
                              const char* message)
{
    if (details) {
        details->state = state;
    }
    return MeasurementResult::failure(MeasurementStatus::OutOfRange, message);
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
    // Average eight readings to reduce noise. The 12-bit ADC reads 4095 at 3.30 V.
    uint32_t sum = 0;
    for (int i = 0; i < sample_count; ++i) {
        if (HAL_ADC_Start(&adc_) != HAL_OK)
            return MeasurementStatus::AdcError;
        const auto status = HAL_ADC_PollForConversion(&adc_, 100);
        if (status == HAL_OK) {
            sum += HAL_ADC_GetValue(&adc_);
        }
        // Stop the ADC even when the conversion timed out.
        if (HAL_ADC_Stop(&adc_) != HAL_OK) {
            return MeasurementStatus::AdcError;
        }
        if (status == HAL_TIMEOUT) {
            return MeasurementStatus::Timeout;
        }
        if (status != HAL_OK) {
            return MeasurementStatus::AdcError;
        }
    }
    volts = sum * (vcc_volts / (sample_count * 4095.0f));
    return MeasurementStatus::Ok;
}

MeasurementStatus DiodeMeter::measure_direction(Pin drive_a, bool a_high, float& drop)
{
    // Drive the two ends in opposite directions and let the voltage settle.
    HardwareManager::write(drive_a, a_high ? GPIO_PIN_SET : GPIO_PIN_RESET);
    HardwareManager::configure_pin(drive_a, GPIO_MODE_OUTPUT_PP);
    HardwareManager::write(BoardPins::diode_drive_b, a_high ? GPIO_PIN_RESET : GPIO_PIN_SET);
    HAL_Delay(5);
    float va, vb;
    auto status = read_volts(BoardPins::diode_sense_a, BoardPins::diode_channel_a, va);
    if (status == MeasurementStatus::Ok)
        status = read_volts(BoardPins::rc_sense, BoardPins::rc_channel, vb);
    // Disconnect the A drive path and leave B low, even if a read failed.
    HardwareManager::configure_pin(drive_a, GPIO_MODE_ANALOG);
    HardwareManager::write(BoardPins::diode_drive_b, GPIO_PIN_RESET);
    if (status == MeasurementStatus::Ok)
        drop = std::fmax(0.0f, a_high ? va - vb : vb - va);
    return status;
}

MeasurementResult DiodeMeter::read_measurement(Details* details)
{
    auto result = measure_once(details);
    // A small change between the two forward readings can invalidate the estimate.
    // Give the contacts time to settle and take a fresh pair, as Repeat would.
    for (int retry = 0; retry < max_ideality_retries; ++retry) {
        if (result.status != MeasurementStatus::Ok || !details ||
            std::isfinite(details->ideality_factor)) {
            break;
        }
        HAL_Delay(20);
        result = measure_once(details);
    }
    return result;
}

MeasurementResult DiodeMeter::measure_once(Details* details)
{
    if (details) {
        *details = Details{};
    }
    if (!active_) {
        return MeasurementResult::failure(MeasurementStatus::Inactive, "Diode meter inactive");
    }

    // Test both directions with the same resistor so the drops can be compared.
    float drop_ab, drop_ba;
    auto status = measure_direction(BoardPins::diode_drive_a, true, drop_ab);
    if (status != MeasurementStatus::Ok) {
        return adc_failure(status);
    }
    status = measure_direction(BoardPins::diode_drive_a, false, drop_ba);
    if (status != MeasurementStatus::Ok) {
        return adc_failure(status);
    }

    // Keep both drops so the LCD can show what triggered a fault.
    if (details) {
        details->drop_ab_volts = drop_ab;
        details->drop_ba_volts = drop_ba;
    }
    const bool open_ab = drop_ab > open_threshold_v;
    const bool open_ba = drop_ba > open_threshold_v;
    if (open_ab && open_ba) {
        return diode_fault(details, ResultState::OpenCircuit, "Open circuit");
    }
    if (drop_ab < short_threshold_v && drop_ba < short_threshold_v) {
        return diode_fault(details, ResultState::ShortCircuit, "Short circuit");
    }

    // A good diode blocks one direction. The smaller drop is its forward voltage.
    const float forward_volts = std::fmin(drop_ab, drop_ba);
    if (open_ab == open_ba || forward_volts < short_threshold_v) {
        return diode_fault(details, ResultState::FaultyLeaky, "Leaky or resistive");
    }

    // If B to A was blocked, A to B was forward. Repeat the forward test
    // with the larger resistor to get a second reading at a lower current.
    const bool anode_at_a = open_ba;
    float low_current_volts;
    status = measure_direction(BoardPins::diode_drive_a2, anode_at_a, low_current_volts);
    if (status != MeasurementStatus::Ok) {
        return adc_failure(status);
    }

    if (details) {
        details->state = anode_at_a ? ResultState::GoodForward : ResultState::GoodReverse;
        details->forward_current_ma = (vcc_volts - forward_volts) * 1000.0f / high_current_ohms;
        details->ideality_factor = calculate_ideality_factor(low_current_volts, low_current_ohms,
                                                             forward_volts, high_current_ohms, vcc_volts);
    }
    return MeasurementResult::success(forward_volts);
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
