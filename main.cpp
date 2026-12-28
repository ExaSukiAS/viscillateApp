#pragma comment(linker, "/SUBSYSTEM:windows /ENTRY:mainCRTStartup")

#include <iostream>
#include <thread>
#include <atomic>
#include "UIhandler.h"
#include "serial.h"

UIhandler UI;
RPSerial serial(2000000, UI);

std::atomic<bool> isAppRunning = true; // flag to indicate if teh app is still running (only becomes false when the UI window is closed)
std::atomic<bool> rpConnected = false; //  flag to indicate rp2040 connection state
std::atomic<bool> isRpInitialized = false; // flag to if rp2040 requires initialization commands to fetch gain and offset constants and start ADC streaming

#define DEBUG_MODE true

int main() {
    
    #if DEBUG_MODE
        if (AllocConsole()) {
            FILE* fp = nullptr;
            freopen_s(&fp, "CONOUT$", "w", stdout);
            freopen_s(&fp, "CONOUT$", "w", stderr);
            freopen_s(&fp, "CONIN$",  "r", stdin);
            std::ios::sync_with_stdio(true);
            std::cout.clear();
            std::cerr.clear();
        }
    #endif
    
    std::thread serialThread([]() { 
        while (isAppRunning) {
            // Wait until the JavaScript UI is ready
            if (!UI.isJSinitialized) {
                Sleep(50); 
                continue;
            }

            if(!serial.isConnected()){
                if(rpConnected) UI.sendMessageToJS("connState:false");
                rpConnected = false;
                std::cout << "RP2040 not connected, scanning ports...\n";
                serial.scanForRp(isAppRunning);
            } else {
                if(rpConnected == false){
                    UI.sendMessageToJS("connState:true");
                    rpConnected = true;
                    isRpInitialized = false;
                }
            }
            Sleep(1000);
        }
    });

    std::thread rpDataThread([]() { 
        while (isAppRunning) {
            // Wait until the JavaScript UI is ready
            if (!UI.isJSinitialized) {
                Sleep(10); 
                continue;
            }

            if(rpConnected){
                if(isRpInitialized){
                    bool modeChanged = false;
                    uint8_t newMode = 0;
                    serial.readADCChunkToSharedBuffer(modeChanged, newMode);

                    if (modeChanged) UI.sendMessageToJS("mode:" + std::to_string(newMode));
                } else {
                    // Initialize RP2040 by fetching gain and offset constants, 
                    // requesting modes according to UI
                    if(serial.updateGainsAndOffsets() && 
                       serial.setDeviceMode(UI.settings.device_mode, true) && 
                       serial.setTimeFrame(UI.settings.screen_time_frame) && 
                       serial.setSignalPref(UI.settings.signal_mode) && 
                       serial.setOscilloscopeMode(UI.settings.oscilloscope_mode) &&
                       serial.setTriggerEdge(UI.settings.is_trigger_edge_rising) &&
                       serial.setTriggerType(UI.settings.is_trigger_type_auto) &&
                       serial.setTriggerThreshold(UI.settings.trigger_threshold))
                    {
                        isRpInitialized = true;
                    } else {
                        Sleep(10);
                    }
                }
            } else {
                Sleep(50); 
            }
        }
    });

    UI.launch(); // Runs indefinetly while window is open, only iterates to next line when window is closed
    
    isAppRunning = false; // Window was closed, tell the thread to stop looping

    serial.stopADCstream();

    // wait for the threads to exit the loop
    if (serialThread.joinable()) serialThread.join();
    if (rpDataThread.joinable()) rpDataThread.join();

    return 0;
}