// Locale-aware formatting for scene scripts. QuickJS has no `Intl`; clock and calendar scripts
// call `toLocaleTimeString`, `toLocaleDateString` and `Intl.DateTimeFormat` all the time. This
// covers what those scripts use: names and field order come from the system's locale data, the
// layouts follow the common patterns of the Unicode locale data.
(function (native) {
'use strict';

const ENGLISH = {
	tag: 'en-US',
	months: ['January', 'February', 'March', 'April', 'May', 'June', 'July', 'August', 'September', 'October',
		'November', 'December'],
	monthsShort: ['Jan', 'Feb', 'Mar', 'Apr', 'May', 'Jun', 'Jul', 'Aug', 'Sep', 'Oct', 'Nov', 'Dec'],
	days: ['Sunday', 'Monday', 'Tuesday', 'Wednesday', 'Thursday', 'Friday', 'Saturday'],
	daysShort: ['Sun', 'Mon', 'Tue', 'Wed', 'Thu', 'Fri', 'Sat'],
	am: 'AM',
	pm: 'PM',
	decimal: '.',
	group: ',',
	order: 'mdy',
	separator: '/',
	hour12: true
};
const cache = new Map();

function localeData(locales) {
	let tag = Array.isArray(locales) ? locales[0] : locales;
	tag = (typeof tag === 'string' && tag.length > 0) ? tag : '';
	let data = cache.get(tag);
	if (data === undefined) {
		const found = native.localeNames(tag);
		data = found ? Object.assign({}, ENGLISH, found) : (tag.toLowerCase().startsWith('en-gb')
			? Object.assign({}, ENGLISH, { tag: 'en-GB', order: 'dmy', hour12: false })
			: ENGLISH);
		if (tag !== '' && found) {
			data.tag = tag;
		}
		cache.set(tag, data);
	}
	return data;
}

function pad(value, digits) {
	let text = String(Math.abs(Math.trunc(value)));
	while (text.length < digits) {
		text = '0' + text;
	}
	return text;
}

// the fields of an instant in a time zone (the local one when none is named)
function fieldsOf(date, timeZone) {
	const time = date.getTime();
	if (Number.isNaN(time)) {
		return null;
	}
	if (timeZone !== undefined && timeZone !== null) {
		const offset = String(timeZone).toUpperCase() === 'UTC' ? 0 : native.zoneOffset(String(timeZone), time);
		if (offset === undefined) {
			throw new RangeError('Invalid time zone specified: ' + timeZone);
		}
		const shifted = new Date(time + offset * 60000);
		return {
			year: shifted.getUTCFullYear(), month: shifted.getUTCMonth(), day: shifted.getUTCDate(),
			weekday: shifted.getUTCDay(), hour: shifted.getUTCHours(), minute: shifted.getUTCMinutes(),
			second: shifted.getUTCSeconds(), millisecond: shifted.getUTCMilliseconds()
		};
	}
	return {
		year: date.getFullYear(), month: date.getMonth(), day: date.getDate(), weekday: date.getDay(),
		hour: date.getHours(), minute: date.getMinutes(), second: date.getSeconds(),
		millisecond: date.getMilliseconds()
	};
}

const DATE_KEYS = ['weekday', 'year', 'month', 'day'];
const TIME_KEYS = ['hour', 'minute', 'second', 'fractionalSecondDigits'];

// `need`: what the caller is about ('date', 'time' or 'any'); `fallback`: what to show when
// the options name no field at all
function resolve(options, need, fallback) {
	const given = (options === undefined || options === null) ? {} : Object(options);
	const out = {};
	for (const key of [...DATE_KEYS, ...TIME_KEYS, 'hour12', 'hourCycle', 'timeZone', 'timeZoneName', 'era']) {
		if (given[key] !== undefined) {
			out[key] = given[key];
		}
	}
	const dateStyle = given.dateStyle, timeStyle = given.timeStyle;
	if (dateStyle !== undefined) {
		if (dateStyle === 'full') {
			out.weekday = 'long';
		}
		out.month = dateStyle === 'short' ? 'numeric' : (dateStyle === 'medium' ? 'short' : 'long');
		out.day = 'numeric';
		out.year = dateStyle === 'short' ? '2-digit' : 'numeric';
	}
	if (timeStyle !== undefined) {
		out.hour = 'numeric';
		out.minute = '2-digit';
		if (timeStyle !== 'short') {
			out.second = '2-digit';
		}
	}
	if (dateStyle === undefined && timeStyle === undefined) {
		const hasDate = DATE_KEYS.some((key) => out[key] !== undefined);
		const hasTime = TIME_KEYS.some((key) => out[key] !== undefined);
		const wantDate = fallback === 'date' || fallback === 'all';
		const wantTime = fallback === 'time' || fallback === 'all';
		if ((need === 'date' || need === 'any') && !hasDate && wantDate && !(need === 'any' && hasTime)) {
			out.year = 'numeric';
			out.month = 'numeric';
			out.day = 'numeric';
		}
		if ((need === 'time' || need === 'any') && !hasTime && wantTime && !(need === 'any' && hasDate)) {
			out.hour = 'numeric';
			out.minute = '2-digit';
			out.second = '2-digit';
		}
	}
	return out;
}

function partsOf(date, data, options) {
	const fields = fieldsOf(date, options.timeZone);
	if (fields === null) {
		return [{ type: 'literal', value: 'Invalid Date' }];
	}
	const parts = [];
	const literal = (value) => { parts.push({ type: 'literal', value: value }); };
	const name = (list, short, style, index) => {
		const value = style === 'long' ? list[index] : short[index];
		return style === 'narrow' ? Array.from(value)[0] : value;
	};

	const textualMonth = options.month === 'long' || options.month === 'short' || options.month === 'narrow';
	const year = options.year === undefined ? undefined
		: (options.year === '2-digit' ? pad(fields.year % 100, 2) : String(fields.year));
	const month = options.month === undefined ? undefined
		: (textualMonth ? name(data.months, data.monthsShort, options.month, fields.month)
			: (options.month === '2-digit' ? pad(fields.month + 1, 2) : String(fields.month + 1)));
	const day = options.day === undefined ? undefined
		: (options.day === '2-digit' ? pad(fields.day, 2) : String(fields.day));
	const weekday = options.weekday === undefined ? undefined
		: name(data.days, data.daysShort, options.weekday, fields.weekday);

	const hasDate = year !== undefined || month !== undefined || day !== undefined;
	if (weekday !== undefined) {
		parts.push({ type: 'weekday', value: weekday });
		if (hasDate) {
			literal(', ');
		}
	}
	if (hasDate) {
		const order = data.order;
		const pieces = [];
		for (const letter of order) {
			if (letter === 'y' && year !== undefined) {
				pieces.push({ type: 'year', value: year });
			} else if (letter === 'm' && month !== undefined) {
				pieces.push({ type: 'month', value: month });
			} else if (letter === 'd' && day !== undefined) {
				pieces.push({ type: 'day', value: day });
			}
		}
		for (let i = 0; i < pieces.length; i++) {
			if (i > 0) {
				const before = pieces[i - 1].type, now = pieces[i].type;
				if (!textualMonth) {
					literal(data.separator);
				} else if (before === 'day' && now === 'month') {
					literal(data.separator === '.' ? '. ' : ' ');
				} else if (now === 'year' && order === 'mdy' && before === 'day') {
					literal(', ');
				} else {
					literal(' ');
				}
			}
			parts.push(pieces[i]);
		}
	}

	const hasTime = options.hour !== undefined || options.minute !== undefined || options.second !== undefined;
	if (hasTime) {
		if (parts.length > 0) {
			literal(', ');
		}
		let hour12 = data.hour12;
		if (options.hour12 !== undefined) {
			hour12 = !!options.hour12;
		} else if (options.hourCycle !== undefined) {
			hour12 = options.hourCycle === 'h11' || options.hourCycle === 'h12';
		}
		let first = true;
		const separate = () => {
			if (!first) {
				literal(':');
			}
			first = false;
		};
		if (options.hour !== undefined) {
			let hour = fields.hour;
			if (hour12) {
				hour = hour % 12;
				if (hour === 0 && options.hourCycle !== 'h11') {
					hour = 12;
				}
			}
			separate();
			const two = options.hour === '2-digit' || (!hour12 && options.minute !== undefined);
			parts.push({ type: 'hour', value: two ? pad(hour, 2) : String(hour) });
		}
		if (options.minute !== undefined) {
			separate();
			const alone = options.hour === undefined && options.second === undefined;
			parts.push({
				type: 'minute',
				value: (alone && options.minute !== '2-digit') ? String(fields.minute) : pad(fields.minute, 2)
			});
		}
		if (options.second !== undefined) {
			separate();
			const alone = options.hour === undefined && options.minute === undefined;
			parts.push({
				type: 'second',
				value: (alone && options.second !== '2-digit') ? String(fields.second) : pad(fields.second, 2)
			});
			const digits = Number(options.fractionalSecondDigits);
			if (digits >= 1 && digits <= 3) {
				literal(data.decimal);
				parts.push({ type: 'fractionalSecond', value: pad(fields.millisecond, 3).slice(0, digits) });
			}
		}
		if (hour12 && options.hour !== undefined) {
			literal(' ');
			parts.push({ type: 'dayPeriod', value: fields.hour < 12 ? data.am : data.pm });
		}
	}
	return parts;
}

function formatDate(date, locales, options, need, fallback) {
	const data = localeData(locales);
	return partsOf(date, data, resolve(options, need, fallback)).map((part) => part.value).join('');
}

class DateTimeFormat {
	constructor(locales, options) {
		this._data = localeData(locales);
		this._options = resolve(options, 'any', 'date');
	}
	format(date) {
		return this.formatToParts(date).map((part) => part.value).join('');
	}
	formatToParts(date) {
		const when = date === undefined ? new Date() : (date instanceof Date ? date : new Date(date));
		return partsOf(when, this._data, this._options);
	}
	formatRange(start, end) {
		return this.format(start) + ' – ' + this.format(end);
	}
	resolvedOptions() {
		const out = Object.assign({}, this._options);
		out.locale = this._data.tag;
		out.calendar = 'gregory';
		out.numberingSystem = 'latn';
		if (out.timeZone === undefined) {
			out.timeZone = native.env('timeZone');
		}
		return out;
	}
	static supportedLocalesOf(locales) {
		return Array.isArray(locales) ? locales.slice() : (locales === undefined ? [] : [String(locales)]);
	}
}

function groupDigits(text, separator) {
	let out = '';
	for (let i = 0; i < text.length; i++) {
		if (i > 0 && (text.length - i) % 3 === 0) {
			out += separator;
		}
		out += text[i];
	}
	return out;
}

function formatNumber(value, locales, options) {
	const data = localeData(locales);
	const given = (options === undefined || options === null) ? {} : Object(options);
	let number = Number(value);
	if (Number.isNaN(number)) {
		return 'NaN';
	}
	const style = given.style;
	if (style === 'percent') {
		number *= 100;
	}
	if (!Number.isFinite(number)) {
		return (number < 0 ? '-' : '') + '∞';
	}
	const currency = style === 'currency';
	let minimum = given.minimumFractionDigits, maximum = given.maximumFractionDigits;
	if (minimum === undefined) {
		minimum = currency ? 2 : 0;
	}
	if (maximum === undefined) {
		maximum = Math.max(minimum, currency ? 2 : (style === 'percent' ? 0 : 3));
	}
	minimum = Math.max(0, Math.min(20, Math.trunc(minimum)));
	maximum = Math.max(minimum, Math.min(20, Math.trunc(maximum)));

	let digits = Math.abs(number).toFixed(maximum);
	let whole = digits, fraction = '';
	const dot = digits.indexOf('.');
	if (dot >= 0) {
		whole = digits.slice(0, dot);
		fraction = digits.slice(dot + 1);
		while (fraction.length > minimum && fraction.endsWith('0')) {
			fraction = fraction.slice(0, -1);
		}
	}
	const integerDigits = Math.max(1, Math.min(21, Math.trunc(given.minimumIntegerDigits || 1)));
	while (whole.length < integerDigits) {
		whole = '0' + whole;
	}
	if (given.useGrouping !== false && given.useGrouping !== 'false') {
		whole = groupDigits(whole, data.group);
	}
	const negative = number < 0 && (Number(whole.replace(/\D/g, '')) !== 0 || /[1-9]/.test(fraction));
	let text = (negative ? '-' : '') + whole + (fraction.length > 0 ? data.decimal + fraction : '');
	if (style === 'percent') {
		text += '%';
	} else if (currency) {
		const code = String(given.currency || '').toUpperCase();
		const symbol = { USD: '$', EUR: '€', GBP: '£', JPY: '¥' }[code] || (code + ' ');
		text = (negative ? '-' : '') + symbol + text.slice(negative ? 1 : 0);
	}
	return text;
}

class NumberFormat {
	constructor(locales, options) {
		this._locales = locales;
		this._options = options;
	}
	format(value) {
		return formatNumber(value, this._locales, this._options);
	}
	formatToParts(value) {
		return [{ type: 'literal', value: this.format(value) }];
	}
	resolvedOptions() {
		return Object.assign({ locale: localeData(this._locales).tag, numberingSystem: 'latn' }, this._options);
	}
	static supportedLocalesOf(locales) {
		return DateTimeFormat.supportedLocalesOf(locales);
	}
}

class PluralRules {
	select(value) {
		return Number(value) === 1 ? 'one' : 'other';
	}
	resolvedOptions() {
		return { locale: 'en-US', type: 'cardinal' };
	}
}

class Collator {
	compare(a, b) {
		return String(a).localeCompare(String(b));
	}
	resolvedOptions() {
		return { locale: 'en-US' };
	}
}

const define = (target, name, value) => {
	Object.defineProperty(target, name, { value: value, writable: true, configurable: true, enumerable: false });
};

define(Date.prototype, 'toLocaleString', function (locales, options) {
	return formatDate(this, locales, options, 'any', 'all');
});
define(Date.prototype, 'toLocaleDateString', function (locales, options) {
	return formatDate(this, locales, options, 'date', 'date');
});
define(Date.prototype, 'toLocaleTimeString', function (locales, options) {
	return formatDate(this, locales, options, 'time', 'time');
});
define(Number.prototype, 'toLocaleString', function (locales, options) {
	return formatNumber(this, locales, options);
});

// scripts call these with and without `new`
const callable = (Class) => {
	const make = function (...args) {
		return new Class(...args);
	};
	make.prototype = Class.prototype;
	make.supportedLocalesOf = Class.supportedLocalesOf;
	return make;
};

define(globalThis, 'Intl', {
	DateTimeFormat: callable(DateTimeFormat),
	NumberFormat: callable(NumberFormat),
	PluralRules: callable(PluralRules),
	Collator: callable(Collator),
	getCanonicalLocales(locales) {
		return DateTimeFormat.supportedLocalesOf(locales);
	}
});
})
