#include "UIhandler.h"
#include "serial.h"

void UIhandler::handleJSIPCmsg(std::wstring msg) {
    std::vector<std::wstring> msgParts = splitWstring(msg, L':');
    if (msgParts.empty()) return;

    if (msgParts[0] == L"ready") {
        setupLiveSharedBuffer();
        setupStaticSharedBuffer();
        isJSinitialized = true;
    } else if (msgParts[0] == L"graphSettings" && msgParts.size() >= 2) {
        settings.screen_time_frame = std::stof(msgParts[1]);

        if (serial) {
            if (serial->setTimeFrame(settings.screen_time_frame)) {
                std::cout << "[UIhandler] Time frame updated to: " << settings.screen_time_frame << " ms\n";
            } else {
                std::cout << "[UIhandler] Time frame update rejected by RPSerial.\n";
            }
        }
    } else if (msgParts[0] == L"signalPref" && msgParts.size() >= 2) {
        std::wstring pref = msgParts[1];
        if (pref == L"hiRes") {
            settings.signal_mode = 0;
            if (serial) serial->setSignalPref(false);
        } else if (pref == L"peak") {
            settings.signal_mode = 1;
            if (serial) serial->setSignalPref(true);
        }
    } else if (msgParts[0] == L"mode" && msgParts.size() >= 2) {
        std::wstring mode = msgParts[1];
        if (mode == L"oscilloscope") {
            settings.device_mode = 0;
            if (serial) serial->setDeviceMode(0);
        } else if (mode == L"voltmeter") {
            settings.device_mode = 1;
            if (serial) serial->setDeviceMode(1);
        } else if (mode == L"pause") {
            if (serial) serial->stopADCstream();
            if (settings.device_mode == 0){
                // Only request for static samples when:
                //   (0 < t <= 375ms at oversampling mode) OR (0 < t <= 750ms at peak-detection mode)
                if ((settings.signal_mode == 0 && settings.screen_time_frame <= 375) || (settings.signal_mode == 1 && settings.screen_time_frame <= 750)){
                    serial->requestForStaticSamples();
                }
            }
        } else if (mode == L"play") {
            if (serial) serial->setDeviceMode(settings.device_mode);
        }
    } else if (msgParts[0] == L"oscilloscopeMode" && msgParts.size() >= 2) {
        if (msgParts[1] == L"roll")         settings.oscilloscope_mode = 0;
        else if (msgParts[1] == L"trigger") settings.oscilloscope_mode = 1;
        else if (msgParts[1] == L"record")  settings.oscilloscope_mode = 2;

        if (serial) serial->setOscilloscopeMode(settings.oscilloscope_mode);
    } else if (msgParts[0] == L"triggerEdge" && msgParts.size() >= 2){
        if (msgParts[1] == L"rising")       settings.is_trigger_edge_rising = 1;
        else if (msgParts[1] == L"falling") settings.is_trigger_edge_rising = 0; 
        
        if (serial) serial->setTriggerEdge(settings.is_trigger_edge_rising);
    } else if (msgParts[0] == L"triggerType" && msgParts.size() >= 2){
        if (msgParts[1] == L"auto")       settings.is_trigger_type_auto = 1;
        else if (msgParts[1] == L"manual") settings.is_trigger_type_auto = 0; 
        
        if (serial) serial->setTriggerType(settings.is_trigger_type_auto);
    } else if (msgParts[0] == L"triggerThresh" && msgParts.size() >= 2){
        settings.trigger_threshold = std::stof(msgParts[1]);
        if (serial) serial->setTriggerThreshold(settings.trigger_threshold);
    } 
}