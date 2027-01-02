#include "serial.h"
#include "debugging.h"
#include <algorithm>

RPSerial::RP_DATA_PROCESSOR::RP_DATA_PROCESSOR(RPSerial& p) : parent(p) {}

void RPSerial::RP_DATA_PROCESSOR::set_data_parents(double gain, double offset, const size_t USB_DATA_WORDS, const std::vector<uint16_t>& payload_elements){
    this->gain = gain;
    this->offset = offset;
    this->USB_DATA_WORDS = USB_DATA_WORDS;
    this->payload_elements = &payload_elements;
}

// simply puts data from payload_elements to voltArray
void RPSerial::RP_DATA_PROCESSOR::simple_voltArray_write(std::vector<float>& voltArray, bool samples_in_pair) {
    const auto& payload = *payload_elements;
    for (int i = 0; i < USB_DATA_WORDS; i++) {
        float volt = static_cast<float>((payload[i] * gain + offset));
        voltArray.push_back(volt);
        if (!samples_in_pair) voltArray.push_back(volt); // Push twice if RP2040 is sending single-data to align with UI constraints
    } 
}

// When time frame < 0.5ms, the rp2040 send the data of whole 0.5ms regardless of the time frame
// Here, the number of samples in the requested time frame is smaller than the number of samples we can show in a single frame of graph of UI (1000 points)
// this function generates intermediate samples in between samples to generate strictly 1000 samples for the UI
void RPSerial::RP_DATA_PROCESSOR::sample_upscaling_voltArray_write(std::vector<float>& voltArray){
    const auto& payload = *payload_elements;
    double timeFraction = static_cast<double>(parent.UI.settings.screen_time_frame) * 2.0;
    double numEffectiveSamples = USB_DATA_WORDS * timeFraction; // Number of effective input samples in the requested time frame

    for (size_t k = 0; k < USB_DATA_WORDS; k++) {
        // Map output index k [0 .. USB_DATA_WORDS-1] onto input pair index [0 .. numEffectiveSamples]
        double pos = (static_cast<double>(k) / USB_DATA_WORDS) * numEffectiveSamples;
        size_t idx0 = static_cast<size_t>(pos);
        if (idx0 >= USB_DATA_WORDS - 1) idx0 = USB_DATA_WORDS - 1;
        size_t idx1 = (idx0 + 1 < USB_DATA_WORDS) ? (idx0 + 1) : (USB_DATA_WORDS - 1);
        double frac = pos - idx0;

        double adc0 = static_cast<double>(payload[idx0]);
        double adc1 = static_cast<double>(payload[idx1]);

        double adcInterp = adc0 + frac * (adc1 - adc0);
        float voltInterp = static_cast<float>(adcInterp * gain + offset);

        // Push twice to preserve the UI's expected pair format
        voltArray.push_back(voltInterp);
        voltArray.push_back(voltInterp);
    }   
}

// For voltmeter mode
void RPSerial::RP_DATA_PROCESSOR::handle_volt_meter(){
    const auto& payload = *payload_elements;

    uint16_t adc = payload[0];
    float voltage = static_cast<float>((adc * gain + offset));

    debug_printf("Average voltmeter voltage: %.2f\n", voltage);

    std::ostringstream jsMessage;
    jsMessage << "voltmeterReading:" << voltage;
    parent.UI.sendMessageToJS(jsMessage.str()); // send data to UI 
}

// processes static samples and sends them to UI
void RPSerial::RP_DATA_PROCESSOR::handle_static_samples(bool data_accumulation){
    const auto& payload = *payload_elements;

    if(data_accumulation){
        // The history is our own ring, so the RP2040's payload is not used here
        if (ring_size == 0) return; // nothing recorded yet

        // Put the ring in time order: oldest at index 0, newest at the end
        const uint32_t oldest = parent.latest_sample_idx_in_static_data;
        std::rotate(static_samples_data, static_samples_data + oldest, static_samples_data + ring_size);
        parent.latest_sample_idx_in_static_data = 0; // the ring stays valid: oldest is now at 0

        parent.UI.updateSamplingRate(240000);
        parent.UI.share_static_frame(static_samples_data, ring_size - 1, ring_size);
        return;
    }

    // Calculate volage based on adc values
    for (size_t i = 0; i < USB_DATA_WORDS && i < STATIC_DATA_MAX_LEN; i++) {
        static_samples_data[i] = static_cast<float>(payload[i] * gain + offset);
    }

    if (parent.latest_sample_idx_in_static_data < STATIC_DATA_MAX_LEN && parent.latest_sample_idx_in_static_data < USB_DATA_WORDS) {
        parent.UI.share_static_frame(static_samples_data, parent.latest_sample_idx_in_static_data, USB_DATA_WORDS);
    }
}

// sends live samples to UI
void RPSerial::RP_DATA_PROCESSOR::share_live_data_to_ui_simple(bool is_trigger_frame_start, std::vector<float>& voltArray){
    if (parent.UI.settings.oscilloscope_mode == 1) {
        // TRIGGER MODE LOGIC 

        if (is_trigger_frame_start) {
            voltArray_trigger_elements_written = 0; // Start fresh at index 0
        }

        // Ignore orphan continuation packets if we haven't seen a frame start yet
        if (is_trigger_frame_start || voltArray_trigger_elements_written > 0) {
            size_t spaceLeft = (voltArray_trigger_elements_written < parent.UI.maxPointsPerGraphFrame)
                ? (parent.UI.maxPointsPerGraphFrame - voltArray_trigger_elements_written)
                : 0;
            size_t toCopy = (voltArray.size() < spaceLeft) ? voltArray.size() : spaceLeft;

            if (toCopy > 0) {
                memcpy(&voltArray_trigger[voltArray_trigger_elements_written], voltArray.data(), toCopy * sizeof(float));
                voltArray_trigger_elements_written += toCopy;
            }

            if (voltArray_trigger_elements_written >= parent.UI.maxPointsPerGraphFrame) {
                parent.UI.share_live_frame(voltArray_trigger, parent.UI.maxPointsPerGraphFrame);
                voltArray_trigger_elements_written = 0;
            }
        }
    } else if (parent.UI.settings.oscilloscope_mode == 0) {
        // ROLL MODE LOGIC 

        voltArray_trigger_elements_written = 0;
        if (voltArray.empty()) return; // very long time frames: no new point in this packet
        parent.UI.share_live_frame(voltArray.data(), voltArray.size());   

        debug_printf("Latest Live Min/Max: %.2f, %.2f \n", voltArray[voltArray.size() - 2], voltArray[voltArray.size() - 1]);   // Print the latest min/max       
    }
}

// processes incoming data from RP2040 in data accumulation, stores the data and sends live data to UI via decimation
void RPSerial::RP_DATA_PROCESSOR::process_and_send_decimated_data_from_accumulation_samples(std::vector<float>& voltArray){
    const auto& payload = *payload_elements;

    uint32_t total_samples_in_time_frame = static_cast<uint32_t>(
        std::lround(parent.UI.settings.screen_time_frame * USB_MAX_SAMPLES_PER_15_MS / 15.0)
    );
    if (total_samples_in_time_frame > static_cast<uint32_t>(STATIC_DATA_MAX_LEN)) {
        total_samples_in_time_frame = STATIC_DATA_MAX_LEN;
    }

    // New time frame, or just entered this mode: start a clean history
    if (total_samples_in_time_frame != ring_size) {
        ring_size = total_samples_in_time_frame;
        std::fill_n(static_samples_data, ring_size, 0.0f);
        parent.latest_sample_idx_in_static_data = 0;
        bin_phase = 0;
        bin_count = 0;
    }

    const uint32_t points_per_screen = parent.UI.maxPointsPerGraphFrame / 2;
    const bool peak_detect = parent.UI.settings.signal_mode == 1;
    uint32_t write_idx = parent.latest_sample_idx_in_static_data; // next slot = oldest sample

    for (size_t i = 0; i < USB_DATA_WORDS; i++) {
        const float volt = static_cast<float>(payload[i] * gain + offset);

        static_samples_data[write_idx] = volt;
        if (++write_idx == ring_size) write_idx = 0; // wrap inside the screen

        // One live point = ring_size / 1000 samples. It keeps filling across USB packets.
        if (bin_count == 0) { bin_sum = 0.0f; bin_min = volt; bin_max = volt; }
        bin_sum += volt;
        if (volt < bin_min) bin_min = volt;
        if (volt > bin_max) bin_max = volt;
        bin_count++;

        bin_phase += points_per_screen;
        if (bin_phase >= ring_size) { // gives exactly 1000 points per ring_size samples
            bin_phase -= ring_size;
            const float avg = bin_sum / bin_count;
            voltArray.push_back(peak_detect ? bin_min : avg);
            voltArray.push_back(peak_detect ? bin_max : avg);
            bin_count = 0;
        }
    }

    parent.latest_sample_idx_in_static_data = write_idx;
}