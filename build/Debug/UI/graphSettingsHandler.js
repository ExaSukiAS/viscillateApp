import { changeDisplayTimeFrame, changeGraphVoltageRange } from "./graph.js";

export const elements = [
    {
        name: "voltRange",
        currentValue: 70,
        currentScale: 1,
        decreaseBtn: document.querySelector("#voltDecrease"),
        increaseBtn: document.querySelector("#voltIncrease"),
        valueInput: document.querySelector("#voltRangeValue"),
        currentUnitText: document.querySelector("#voltUnitShow"),
        units: [
            { scale: 1000, text: "mV", button: document.querySelector("#voltUnit1") },
            { scale: 1, text: "V", button: document.querySelector("#voltUnit2") }
        ]
    },
    {
        name: "voltOffset",
        currentValue: 0,
        currentScale: 1,
        decreaseBtn: document.querySelector("#offsetDecrease"),
        increaseBtn: document.querySelector("#offsetIncrease"),
        valueInput: document.querySelector("#voltOffsetValue"),
        currentUnitText: document.querySelector("#offsetUnitShow"),
        units: [
            { scale: 1000, text: "mV", button: document.querySelector("#offsetUnit1") },
            { scale: 1, text: "V", button: document.querySelector("#offsetUnit2") }
        ]
    },
    {
        name: "timeFrame",
        currentValue: 100,
        currentScale: 1,
        decreaseBtn: document.querySelector("#timeDecrease"),
        increaseBtn: document.querySelector("#timeIncrease"),
        valueInput: document.querySelector("#timeFrameValue"),
        currentUnitText: document.querySelector("#timeUnitShow"),
        units: [
            { scale: 1000, text: "µs", button: document.querySelector("#timeUnit1") },
            { scale: 1, text: "ms", button: document.querySelector("#timeUnit2") }
        ]
    }
];

// Debounce helper
const debounce = (fn, delay = 300) => {
    let timeoutId;
    return (...args) => {
        clearTimeout(timeoutId);
        timeoutId = setTimeout(() => fn(...args), delay);
    };
};

// Calls callback on both user input and programmatic JS value changes
const observeInputChanges = (input, callback) => {
    if (!input) return;

    const valueDesc = Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "value");
    const valueAsNumberDesc = Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, "valueAsNumber");

    // User interactions
    input.addEventListener("input", callback);
    input.addEventListener("change", callback);

    // Programmatic: input.value = ...
    Object.defineProperty(input, "value", {
        get() {
            return valueDesc.get.call(this);
        },
        set(val) {
            const prev = valueDesc.get.call(this);
            valueDesc.set.call(this, val);
            if (valueDesc.get.call(this) !== prev) {
                callback();
            }
        }
    });

    // Programmatic: input.valueAsNumber = ...
    Object.defineProperty(input, "valueAsNumber", {
        get() {
            return valueAsNumberDesc.get.call(this);
        },
        set(val) {
            const prev = valueAsNumberDesc.get.call(this);
            valueAsNumberDesc.set.call(this, val);
            if (!Object.is(valueAsNumberDesc.get.call(this), prev)) {
                callback();
            }
        }
    });

    // Programmatic: input.stepUp() / input.stepDown()
    ["stepUp", "stepDown"].forEach((method) => {
        const original = HTMLInputElement.prototype[method];
        input[method] = function (...args) {
            const prev = valueDesc.get.call(this);
            original.apply(this, args);
            if (valueDesc.get.call(this) !== prev) {
                callback();
            }
        };
    });
};

// Adds the functionality to continuously increase/decrease the value in an input when the user holds the + or - button
const setupHoldButton = (btn, action) => {
    let holdTimeout;
    let holdInterval;

    const stop = () => {
        clearTimeout(holdTimeout);
        clearInterval(holdInterval);
    };

    btn.addEventListener("pointerdown", (e) => {
        if (e.button !== 0 && e.pointerType === "mouse") return; // Left-click only

        action(); // Trigger immediately on first press

        // Wait 400ms before starting rapid fire
        holdTimeout = setTimeout(() => {
            holdInterval = setInterval(action, 50); // Repeat every 50ms
        }, 400);
    });

    // Stop repeating when released or if pointer leaves the button
    btn.addEventListener("pointerup", stop);
    btn.addEventListener("pointerleave", stop);
    btn.addEventListener("pointercancel", stop);
};

elements.forEach((element) => {
    setupHoldButton(element.decreaseBtn, () => element.valueInput.stepDown());
    setupHoldButton(element.increaseBtn, () => element.valueInput.stepUp());

    element.units.forEach((unit, idx) => {
        unit.button.addEventListener("click", () => {
            element.currentUnitText.innerHTML = unit.text;

            unit.button.classList.add("active");
            element.units[idx == 1 ? 0 : 1].button.classList.remove("active");

            const multiplier = unit.scale / element.currentScale;
            element.valueInput.valueAsNumber = element.valueInput.valueAsNumber * multiplier;

            const currentStep = Number(element.valueInput.getAttribute("step")).toFixed(2);
            element.valueInput.setAttribute("step", currentStep * multiplier);

            const currentMin = Number(element.valueInput.getAttribute("min"));
            element.valueInput.setAttribute("min", currentMin * multiplier);

            const currentMax = Number(element.valueInput.getAttribute("max"));
            element.valueInput.setAttribute("max", currentMax * multiplier);

            element.currentScale = unit.scale;
        });
    });

    element.valueInput.addEventListener("change", () => {
        const userSetValue = element.valueInput.valueAsNumber;
        const currentMin = Number(element.valueInput.getAttribute("min"));
        const currentMax = Number(element.valueInput.getAttribute("max"));

        if (userSetValue > currentMax) {
            element.valueInput.valueAsNumber = currentMax;
        } else if (userSetValue < currentMin) {
            element.valueInput.valueAsNumber = currentMin;
        }
    });
});

// Debounced graph update handlers (300ms)
const debouncedVoltageChange = debounce(() => {
    const voltRange = elements[0].valueInput.valueAsNumber / elements[0].currentScale;
    const voltOffset = elements[1].valueInput.valueAsNumber / elements[1].currentScale;
    if (Number.isNaN(voltRange) || Number.isNaN(voltOffset)) return;

    elements[0].currentValue = voltRange;
    elements[1].currentValue = voltOffset;
    changeGraphVoltageRange(-voltRange + voltOffset, voltRange + voltOffset);
}, 300);

const debouncedTimeFrameChange = debounce(() => {
    const timeFrame = elements[2].valueInput.valueAsNumber / elements[2].currentScale;
    if (Number.isNaN(timeFrame)) return;

    if(timeFrame < 0.01) return; // Prevent sending invalid time frame values to C++ backend

    elements[2].currentValue = timeFrame;
    changeDisplayTimeFrame(timeFrame);
    window.chrome?.webview?.postMessage?.(`graphSettings:${timeFrame}`); // Send updated time frame to C++ backend
}, 300);

observeInputChanges(elements[0].valueInput, debouncedVoltageChange);
observeInputChanges(elements[1].valueInput, debouncedVoltageChange);
observeInputChanges(elements[2].valueInput, debouncedTimeFrameChange);