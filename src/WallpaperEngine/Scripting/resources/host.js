// The script side of the scene script host. It runs once per scene, after Wallpaper Engine's own
// base classes (Vec2, Vec3, Mat4, createScriptProperties, shared, ...), and builds the objects
// scripts work with on top of a handful of functions the renderer provides.
(function (native) {
'use strict';

const G = globalThis;
const own = (object, key) => Object.prototype.hasOwnProperty.call(object, key);

function report(error, where) {
	let text = String(error);
	if (error && typeof error === 'object' && typeof error.stack === 'string' && error.stack.length > 0) {
		text += '\n' + error.stack.trimEnd();
	}
	native.log(2, where + ': ' + text);
}

// ---------------------------------------------------------------------------------------------
// scene objects: a script object per handle, with the properties and methods the renderer lists
// for it (the renderer keeps them, so a script always meets the same object for the same thing)

// models scripts build: the numbers go to the renderer, the script keeps an object naming them
let modelCount = 0;

function sendModel(kind, token, config) {
	let shapes;
	if (Array.isArray(config)) {
		shapes = config;
	} else if (config && Array.isArray(config.shapes)) {
		shapes = config.shapes;
	} else {
		shapes = [config];
	}
	shapes.forEach((shape, index) => {
		if (shape === undefined) {
			return;
		}
		let error;
		if (shape === null) {
			error = native.model('remove', token, index);
		} else {
			let vertices = shape.vertexBuffer;
			if (vertices !== undefined && vertices !== null && !(vertices instanceof Float32Array)) {
				vertices = new Float32Array(vertices);
			}
			let indices = shape.indexBuffer;
			if (indices !== undefined && indices !== null
				&& !(indices instanceof Uint16Array) && !(indices instanceof Uint32Array)) {
				indices = new Uint32Array(indices);
			}
			let material = shape.material;
			if (material && typeof material.toConfigString === 'function') {
				material = material.toConfigString();
			}
			error = native.model(
				kind, token, index, vertices, indices,
				Array.isArray(shape.vertexFormat) ? shape.vertexFormat.join(',') : undefined,
				material === undefined || material === null ? undefined : String(material),
				!!shape.isVertexBufferDynamic, !!shape.isIndexBufferDynamic
			);
		}
		if (typeof error === 'string') {
			throw new Error(error);
		}
	});
	if (config && !Array.isArray(config) && config.boundingBoxMins && config.boundingBoxMaxs) {
		native.model('bounds', token, 0, config.boundingBoxMins, config.boundingBoxMaxs);
	}
	if (kind !== 'apply') {
		native.model('commit', token, 0);
	}
}

function createModelData(config) {
	const data = typeof G.IModelData === 'function' ? new G.IModelData() : {};
	const token = '$modeldata/' + (++modelCount);
	const hidden = (name, value) => Object.defineProperty(data, name, { value: value, configurable: true });
	hidden('__modelDataToken', token);
	// in a layer description the model is its name
	hidden('toConfigString', () => token);
	hidden('toJSON', () => token);
	hidden('applyData', (shapes) => sendModel('apply', token, shapes));
	hidden('replaceData', (shapes) => sendModel('replace', token, shapes));
	sendModel('shape', token, config);
	return data;
}

function destroyModelData(data) {
	if (data && typeof data.__modelDataToken === 'string') {
		native.model('destroy', data.__modelDataToken, 0);
	}
}

function build(handle) {
	const description = native.describe(handle);
	if (!description) {
		return undefined;
	}
	const object = {};
	Object.defineProperty(object, '__handle', { value: handle });
	Object.defineProperty(object, '__kind', { value: description.kind });
	for (const name of description.properties) {
		Object.defineProperty(object, name, {
			enumerable: true,
			configurable: true,
			get() {
				return native.get(handle, name);
			},
			set(value) {
				native.set(handle, name, value);
			}
		});
	}
	for (const name of description.methods) {
		Object.defineProperty(object, name, {
			writable: true,
			configurable: true,
			value: function (...args) {
				return native.call(handle, name, ...args);
			}
		});
	}
	if (description.kind === 'scene') {
		Object.defineProperty(object, 'createModelData', { writable: true, configurable: true, value: createModelData });
		Object.defineProperty(object, 'destroyModelData', { writable: true, configurable: true, value: destroyModelData });
	}
	if (!description.dynamic) {
		return object;
	}
	// members that are not known ahead: every other name is asked for as it is used
	return new Proxy(object, {
		get(target, name) {
			if (typeof name !== 'string' || name in target) {
				return target[name];
			}
			return native.get(handle, name);
		},
		set(target, name, value) {
			if (typeof name !== 'string' || name in target) {
				target[name] = value;
			} else {
				native.set(handle, name, value);
			}
			return true;
		},
		has(target, name) {
			return name in target || (typeof name === 'string' && native.get(handle, name) !== undefined);
		}
	});
}

// ---------------------------------------------------------------------------------------------
// timers, on scene time
let timers = [];
let timerRun = 0;

function addTimer(callback, delay, repeat) {
	if (typeof callback !== 'function') {
		throw new TypeError('The callback must be a function');
	}
	delay = Number(delay);
	if (!(delay >= 0)) {
		delay = 0;
	}
	const timer = {
		callback: callback, delay: delay, repeat: repeat, due: native.env('runtime') * 1000 + delay,
		script: native.current(), active: true, run: timerRun
	};
	timers.push(timer);
	return function () {
		timer.active = false;
	};
}

function runTimers() {
	if (timers.length === 0) {
		return;
	}
	const now = native.env('runtime') * 1000;
	timerRun++;
	// timers started by a callback wait for the next frame
	for (const timer of timers.slice()) {
		if (!timer.active || timer.run === timerRun || timer.due > now) {
			continue;
		}
		if (timer.repeat) {
			timer.due = Math.max(timer.due + timer.delay, now);
		} else {
			timer.active = false;
		}
		if (!native.enter(timer.script)) {
			// the script that set it is gone
			timer.active = false;
			continue;
		}
		try {
			timer.callback();
		} catch (error) {
			report(error, timer.repeat ? 'setInterval' : 'setTimeout');
		}
	}
	timers = timers.filter((timer) => timer.active);
}

// ---------------------------------------------------------------------------------------------
// audio buffers
const audioBuffers = [];

function updateAudio() {
	for (const buffers of audioBuffers) {
		native.audio(buffers.left.length, buffers.left, buffers.right, buffers.average);
	}
}

// ---------------------------------------------------------------------------------------------
// engine
let userProperties = {};

const engine = {
	AUDIO_RESOLUTION_16: 16,
	AUDIO_RESOLUTION_32: 32,
	AUDIO_RESOLUTION_64: 64,
	isRunningInEditor() {
		return false;
	},
	isPortrait() {
		const size = native.env('screenResolution');
		return size.y > size.x;
	},
	isLandscape() {
		const size = native.env('screenResolution');
		return size.x >= size.y;
	},
	isDesktopDevice() {
		return true;
	},
	isMobileDevice() {
		return false;
	},
	isWallpaper() {
		return !native.env('screensaver');
	},
	isScreensaver() {
		return !!native.env('screensaver');
	},
	isObjectValid(object) {
		return !!object && typeof object === 'object' && own(object, '__handle') && native.valid(object.__handle);
	},
	registerAudioBuffers(resolution) {
		resolution = Number(resolution);
		if (resolution !== 16 && resolution !== 32 && resolution !== 64) {
			throw new RangeError('The audio resolution must be 16, 32 or 64');
		}
		const buffers = {
			left: new Float32Array(resolution),
			right: new Float32Array(resolution),
			average: new Float32Array(resolution)
		};
		audioBuffers.push(buffers);
		native.audio(resolution, buffers.left, buffers.right, buffers.average);
		return buffers;
	},
	registerAsset(file, precache) {
		const name = native.asset(String(file), !!precache);
		const handle = { __asset: name };
		Object.defineProperty(handle, 'toConfigString', {
			value: function () {
				return name;
			}
		});
		return handle;
	},
	setTimeout(callback, delay) {
		return addTimer(callback, delay, false);
	},
	setInterval(callback, delay) {
		return addTimer(callback, delay, true);
	},
	openUserShortcut(name) {
		return !!native.shortcut(String(name));
	}
};

const readOnly = (object, name, get) => {
	Object.defineProperty(object, name, { enumerable: true, get: get, set() {} });
};
for (const name of ['frametime', 'runtime', 'timeOfDay', 'screenResolution', 'canvasSize']) {
	readOnly(engine, name, () => native.env(name));
}
readOnly(engine, 'userProperties', () => {
	const changed = native.userProperties();
	if (changed !== undefined) {
		userProperties = G._Internal.convertUserProperties(changed);
	}
	return userProperties;
});

const input = {};
for (const name of ['cursorWorldPosition', 'cursorScreenPosition', 'cursorLeftDown']) {
	readOnly(input, name, () => native.env(name));
}

// ---------------------------------------------------------------------------------------------
// console
function show(value) {
	if (typeof value === 'string') {
		return value;
	}
	if (value instanceof Error) {
		return String(value);
	}
	if (value !== null && typeof value === 'object' && !own(value, '__handle')) {
		const text = (typeof value.toString === 'function' && value.toString !== Object.prototype.toString
			&& !Array.isArray(value)) ? value.toString() : undefined;
		if (text !== undefined) {
			return text;
		}
		try {
			return JSON.stringify(value);
		} catch (error) {
			return String(value);
		}
	}
	return String(value);
}

const console = {
	log(...values) {
		native.log(0, values.map(show).join(' '));
	},
	error(...values) {
		native.log(2, values.map(show).join(' '));
	}
};
console.info = console.log;
console.debug = console.log;
console.warn = function (...values) {
	native.log(1, values.map(show).join(' '));
};

// ---------------------------------------------------------------------------------------------
// storage that outlives the wallpaper
const place = (location) => (location === 'global' ? 'global' : 'screen');

const localStorage = {
	LOCATION_GLOBAL: 'global',
	LOCATION_SCREEN: 'screen',
	get(key, location) {
		const stored = native.storageGet(String(key), place(location));
		if (stored === undefined) {
			return undefined;
		}
		try {
			return JSON.parse(stored);
		} catch (error) {
			return undefined;
		}
	},
	set(key, value, location) {
		const text = JSON.stringify(value);
		if (text === undefined) {
			native.storageDelete(String(key), place(location));
		} else {
			native.storageSet(String(key), text, place(location));
		}
	},
	delete(key, location) {
		return native.storageDelete(String(key), place(location));
	},
	clear(location) {
		native.storageClear(place(location));
	}
};
// the name before Wallpaper Engine 2.5
localStorage.remove = localStorage.delete;

const fixed = (name, value) => {
	Object.defineProperty(G, name, { value: value, writable: true, configurable: true, enumerable: true });
};
fixed('engine', engine);
fixed('input', input);
fixed('console', console);
fixed('localStorage', localStorage);
fixed('thisScene', undefined);
fixed('thisLayer', undefined);
fixed('thisObject', undefined);

// ---------------------------------------------------------------------------------------------
// what the renderer calls
return {
	build: build,
	tick() {
		updateAudio();
		runTimers();
	},
	// the values the scene gives a script's properties; they arrive as the scene stores them, so
	// bring each to the kind of value the script declared before the base classes assign it
	applyProperties(script, text) {
		const declared = script.scriptProperties;
		if (declared === null || typeof declared !== 'object') {
			return;
		}
		const values = JSON.parse(text);
		for (const key of Object.keys(values)) {
			if (!own(declared, key)) {
				delete values[key];
				continue;
			}
			const before = declared[key];
			const value = values[key];
			if (typeof before === 'string' && typeof value !== 'string') {
				values[key] = String(value);
			} else if (typeof before === 'number' && typeof value === 'string') {
				const number = parseFloat(value);
				if (!Number.isNaN(number)) {
					values[key] = number;
				}
			} else if (typeof before === 'number' && typeof value === 'boolean') {
				values[key] = value ? 1 : 0;
			} else if (typeof before === 'boolean' && typeof value !== 'boolean') {
				values[key] = !(value === 0 || value === '0' || value === 'false' || value === '');
			}
		}
		G._Internal.updateScriptProperties(script, JSON.stringify(values));
	},
	convertUserProperties(text) {
		return G._Internal.convertUserProperties(text);
	}
};
})
