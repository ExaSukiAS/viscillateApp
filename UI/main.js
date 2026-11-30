import { changeConnState, changeVoltageMode, togglePlayPauseBtnActivation, handlePlayPauseBtnClick, updateSignalAnalytics, updateVoltmeterReading, navitageToPage, changeSignalPref, manipulatePlayPauseButtonState } from "/DOMelementFuncs.js";
import { appendGraphData, startGraph } from "./graph.js"; // IMPORT THE NEW FUNCTION

let sharedFloatView = null;
let currentPage = "oscilloscope";

// Capture the memory when C++ posts it after the handshake
window.chrome.webview.addEventListener('sharedbufferreceived', (e) => {
    const rawBuffer = e.getBuffer();
    sharedFloatView = new Float32Array(rawBuffer);
    console.log(`Oscilloscope buffer linked. Capacity: ${sharedFloatView.length} samples.`);
});

// Process incoming sync notifications
window.chrome.webview.addEventListener('message', (e) => {
    if (typeof e.data === "string") {
        const strParts = e.data.split(":");
        const cmdType = strParts[0];
        
        if (cmdType == "sync" && sharedFloatView){
            const startIndex = parseInt(strParts[1], 10);
            const amount = parseInt(strParts[2], 10);
            appendGraphData(sharedFloatView, startIndex, amount); // Push directly to the graph buffer
        } else if (cmdType == "connState"){
            changeConnState(strParts[1] == "true" ? true : false);
            togglePlayPauseBtnActivation(strParts[1] == "true" ? true : false);
            handlePlayPauseBtnClick(); // simulate a click to auto play mode when connection is established
        } else if (cmdType == "mode"){
            changeVoltageMode(strParts[1]);
        } else if(cmdType == "signalAnalytics"){
            const [currentVoltage, Vmax, Vmin, Vpp, Vrms, freq, periodMS, dutyCycle] = strParts[1].split(",");
            updateSignalAnalytics(currentVoltage, Vmax, Vmin, Vpp, Vrms, freq, periodMS, dutyCycle);
        } else if (cmdType == "voltmeterReading"){
            const val = Number(strParts[1]);
            const voltage = Number.isFinite(val) ? val.toFixed(2) : '0.00';

            updateVoltmeterReading(voltage);
        }
    }
});

// Inform C++ that DOM and listeners are initialized
window.addEventListener('DOMContentLoaded', () => {
    window.chrome.webview.postMessage("ready:dom");
});

// Add event listeners for page navigation buttons
document.querySelector("#modeOss").addEventListener('click', () => {
    currentPage = "oscilloscope";
    navitageToPage(currentPage);
    window.chrome.webview.postMessage("mode:oscilloscope");
    manipulatePlayPauseButtonState(true);
    startGraph();
});
document.querySelector("#modeVolt").addEventListener('click', () => {
    currentPage = "voltmeter";
    navitageToPage(currentPage);
    window.chrome.webview.postMessage("mode:voltmeter");
    manipulatePlayPauseButtonState(true);
});

// Add event listeners for signal preference buttons
document.querySelector("#modeHiRes").addEventListener('click', () => {
    changeSignalPref("hiRes");
    window.chrome.webview.postMessage("signalPref:hiRes");
});
document.querySelector("#modePeak").addEventListener('click', () => {
    changeSignalPref("peak");
    window.chrome.webview.postMessage("signalPref:peak");
});