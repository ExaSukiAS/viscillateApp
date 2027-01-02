#include "serial.h"
#include "debugging.h"

// Sets the mode to oscilloscope or voltmeter
// mode -> 0 for oscilloscope, 1 for voltmeter
bool RPSerial::setDeviceMode(int mode, bool drainBuffer) {
    if (!rpConnected || rpPortName.empty()) return false;

    std::lock_guard<std::mutex> lock(streamMutex);

    if (hStream != INVALID_HANDLE_VALUE) {
        CloseHandle(hStream);
        hStream = INVALID_HANDLE_VALUE;
    }

    hStream = openAndConfigureSerial(rpPortName);
    if (hStream == INVALID_HANDLE_VALUE) return false;

    if (drainBuffer) drainRxBuffer(hStream);
    setSerialTimeouts(hStream, MAXDWORD, 10, 50, MAXDWORD);

    uint8_t byteToSend;
    switch (mode) {
        case 0: byteToSend = oscilloscopeStreamByte; break;
        case 1: byteToSend = voltmeterStreamByte; break;
        default: byteToSend = 0x01;
    }

    bool ok = sendCommand(hStream, byteToSend, 0);

    if (ok) {
        UI.settings.device_mode = mode;
    } else {
        debug_cout << "Error requesting RP2040 for ADC stream\n";
        CloseHandle(hStream);
        hStream = INVALID_HANDLE_VALUE;
        return false;
    }

    streamRXBuffer.clear();
    return true;
}

bool RPSerial::stopADCstream() {
    TEMP_hStream temp_hStream = open_temp_hStream(50, 100, 50);
    if (temp_hStream.target == INVALID_HANDLE_VALUE) return false;

    bool ok = sendCommand(temp_hStream.target, streamStopByte, 0);
    if (temp_hStream.openedTemp) CloseHandle(temp_hStream.target);
    return ok;
}

// informs the RP2040 about the desired time frame for the oscilloscope. 
// The RP2040 will then adjust its min/max decimation factor accordingly.
bool RPSerial::setTimeFrame(double timeFrame) {
    TEMP_hStream temp_hStream = open_temp_hStream(50, 100, 50);
    if (temp_hStream.target == INVALID_HANDLE_VALUE) return false;

    double timeFrameUs = timeFrame * 1000.0f; // Convert ms to microseconds

    bool ok = sendCommand(temp_hStream.target, timeFrameSetByte, timeFrameUs);
    if (temp_hStream.openedTemp) CloseHandle(temp_hStream.target);
    if(ok) UI.settings.screen_time_frame = timeFrame;
    return ok;
}

// Sets the signal preference for the oscilloscope. The RP2040 will then adjust its data processing accordingly.
// pref -> true for peak detection, false for high-resolution mode
bool RPSerial::setSignalPref(bool pref){
    TEMP_hStream temp_hStream = open_temp_hStream(50, 100, 50);
    if (temp_hStream.target == INVALID_HANDLE_VALUE) return false;

    bool ok = sendCommand(temp_hStream.target, pref ? peakDetectionByte : oversamplingByte); // rp2040 expects 0x0B for peak detection, 0x0C for high-resolution mode
    if (temp_hStream.openedTemp) CloseHandle(temp_hStream.target);
    if(ok) UI.settings.signal_mode = pref;
    return ok;
}

// Sets oscilloscope mode to roll, trigger or record
// 0 -> roll, 1 -> trigger, 2 -> record
bool RPSerial::setOscilloscopeMode(int mode){
    TEMP_hStream temp_hStream = open_temp_hStream(50, 100, 50);
    if (temp_hStream.target == INVALID_HANDLE_VALUE) return false;

    uint8_t byteToSend;

    switch(mode){
        case 0: byteToSend = ossRollByte; break;
        case 1: byteToSend = ossTriggerByte; break;
        case 2: byteToSend = ossRecordByte; break;
        default: byteToSend = ossRollByte;
    }

    bool ok = sendCommand(temp_hStream.target, byteToSend);
    if (temp_hStream.openedTemp) CloseHandle(temp_hStream.target);
    if(ok) UI.settings.oscilloscope_mode = mode;
    return ok;
}

// Sets trigger edge in trigger mode to RISING or FALLING
// true -> RISING, false -> FALLING
bool RPSerial::setTriggerEdge(bool edge){
    TEMP_hStream temp_hStream = open_temp_hStream(50, 100, 50);
    if (temp_hStream.target == INVALID_HANDLE_VALUE) return false;

    bool ok = sendCommand(temp_hStream.target, edge ? triggerRisingSetByte : triggerFallingSetByte);
    if (temp_hStream.openedTemp) CloseHandle(temp_hStream.target);
    if(ok) UI.settings.is_trigger_edge_rising = edge;
    return ok;
}

// Sets trigger type to auto or manual
// true -> auto, false -> manual
bool RPSerial::setTriggerType(bool type){
    TEMP_hStream temp_hStream = open_temp_hStream(50, 100, 50);
    if (temp_hStream.target == INVALID_HANDLE_VALUE) return false;

    bool ok = sendCommand(temp_hStream.target, type ? triggerAutoByte : triggerManualByte);
    if (temp_hStream.openedTemp) CloseHandle(temp_hStream.target);
    if(ok) UI.settings.is_trigger_type_auto = type;
    return ok;
}

// Sets trigger threshold voltage for trigger mode
bool RPSerial::setTriggerThreshold(double volt){
    TEMP_hStream temp_hStream = open_temp_hStream(50, 100, 50);
    if (temp_hStream.target == INVALID_HANDLE_VALUE) return false;

    bool ok = sendCommand(temp_hStream.target, triggerThreshSetByte, volt);
    if (temp_hStream.openedTemp) CloseHandle(temp_hStream.target);
    if(ok) UI.settings.trigger_threshold = volt;
    return ok;
}

// Requests RP2040 to send the high-resolution static data
bool RPSerial::requestForStaticSamples(){
    TEMP_hStream temp_hStream = open_temp_hStream(50, 100, 50);
    if (temp_hStream.target == INVALID_HANDLE_VALUE) return false;

    bool ok = sendCommand(temp_hStream.target, staticSampleReqByte);
    if (temp_hStream.openedTemp) CloseHandle(temp_hStream.target);
    return ok;
}