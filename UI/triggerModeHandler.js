import { observeInputChanges } from "./HTMLinputObserver.js";

// Debounce helper
const debounce = (fn, delay = 300) => {
    let timeoutId;
    return (...args) => {
        clearTimeout(timeoutId);
        timeoutId = setTimeout(() => fn(...args), delay);
    };
};

document.querySelector("#triggerEdgeSelect").addEventListener("change", () => {
    const value = document.querySelector("#triggerEdgeSelect").value;
    
    if(value === 'rising'){
        window.chrome.webview.postMessage("triggerEdge:rising");
    } else if(value === 'falling'){
        window.chrome.webview.postMessage("triggerEdge:falling");
    }
});

let manualModeArmed = false; // flag to indicate if user is in manual mode or auto mode

document.querySelector("#triggerTypeSelect").addEventListener("change", () => {
    const value = document.querySelector("#triggerTypeSelect").value;

    const manualOptionsContainer = document.querySelector(".trigger-manual-options");
    
    if(value === 'auto'){
        window.chrome.webview.postMessage("triggerType:auto");
        manualOptionsContainer.classList.add('inactive');
        manualModeArmed = false;
    } else if(value === 'manual'){
        window.chrome.webview.postMessage("triggerType:manual");
        manualOptionsContainer.classList.remove('inactive');
        manualModeArmed = true;
    }
});

// The input element and it's constituent buttons
const inputElement = {
    currentValue: 0,
    currentScale: 1,
    valueInput: document.querySelector("#triggerLevelValue"),
    currentUnitText: document.querySelector("#triggerUnitShow"),
    units: [
        { scale: 1000, text: "mV", button: document.querySelector("#triggerVoltUnit1") },
        { scale: 1, text: "V", button: document.querySelector("#triggerVoltUnit2") }
    ]
};

// Add functionalty to the unit selector buttons
inputElement.units.forEach((unit, idx) => {
    unit.button.addEventListener("click", () => {
        inputElement.currentUnitText.innerHTML = unit.text;

        unit.button.classList.add("active");
        inputElement.units[idx == 1 ? 0 : 1].button.classList.remove("active");

        const multiplier = unit.scale / inputElement.currentScale;
        inputElement.valueInput.valueAsNumber = inputElement.valueInput.valueAsNumber * multiplier;

        const currentStep = Number(inputElement.valueInput.getAttribute("step")).toFixed(2);
        inputElement.valueInput.setAttribute("step", currentStep * multiplier);

        const currentMin = Number(inputElement.valueInput.getAttribute("min"));
        inputElement.valueInput.setAttribute("min", currentMin * multiplier);

        const currentMax = Number(inputElement.valueInput.getAttribute("max"));
        inputElement.valueInput.setAttribute("max", currentMax * multiplier);

        inputElement.currentScale = unit.scale;
    });
});

// Add functionalty to the input element
inputElement.valueInput.addEventListener("change", () => {
    const userSetValue = inputElement.valueInput.valueAsNumber;
    const currentMin = Number(inputElement.valueInput.getAttribute("min"));
    const currentMax = Number(inputElement.valueInput.getAttribute("max"));

    if (userSetValue > currentMax) {
        inputElement.valueInput.valueAsNumber = currentMax;
    } else if (userSetValue < currentMin) {
        inputElement.valueInput.valueAsNumber = currentMin;
    }
});

// notify C++ backend about the manual threshold value change
const debouncedTriggerThreshChange = debounce(() => {
    if(manualModeArmed){
        const threshAsVolt = inputElement.valueInput.valueAsNumber / inputElement.currentScale;
        if (Number.isNaN(threshAsVolt)) return;
        window.chrome.webview.postMessage(`triggerThresh:${threshAsVolt}`);
    }
});

observeInputChanges(inputElement.valueInput, debouncedTriggerThreshChange);