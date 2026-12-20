// Calls callback on both user input and programmatic JS value changes
export const observeInputChanges = (input, callback) => {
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