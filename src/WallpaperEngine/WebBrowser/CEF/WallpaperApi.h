#pragma once

namespace WallpaperEngine::WebBrowser::CEF {
/**
 * Wallpaper Engine's JavaScript API for web wallpapers (the parts the page calls): the listener
 * registration functions and the media integration constants. Evaluated in every main frame's
 * context as it is created, before the page's own scripts run; the browser process then feeds
 * the listeners with window.__lwe.audio(...) / window.__lwe.media(kind, event).
 * wallpaperPropertyListener is the page's own object, called directly.
 */
inline constexpr const char* kWallpaperApiShim = R"JS(
(function () {
  if (window.__lwe) return;
  var listeners = { audio: [], status: [], properties: [], thumbnail: [], playback: [], timeline: [] };
  function call(list, event) {
    for (var i = 0; i < list.length; i++) {
      try { list[i](event); } catch (e) { console.error(e); }
    }
  }

  // ---- pause: a paused page does nothing at all. Animation frames and timers that come due are
  // kept and run when the page goes on; CSS animations, media and audio contexts are held.
  var paused = false;
  var held = [];
  var MAX_HELD = 1000;
  var nativeFrame = window.requestAnimationFrame.bind(window);
  var nativeTimeout = window.setTimeout.bind(window);
  var nativeInterval = window.setInterval.bind(window);
  function gate(callback) {
    return function () {
      if (!paused) { return callback.apply(this, arguments); }
      if (held.length < MAX_HELD) { held.push({ callback: callback, self: this, args: arguments }); }
    };
  }
  window.requestAnimationFrame = function (callback) {
    return nativeFrame(typeof callback === 'function' ? gate(callback) : callback);
  };
  window.setTimeout = function (callback) {
    var args = Array.prototype.slice.call(arguments);
    if (typeof callback === 'function') { args[0] = gate(callback); }
    return nativeTimeout.apply(window, args);
  };
  var intervalsDue = [];
  window.setInterval = function (callback) {
    var args = Array.prototype.slice.call(arguments);
    if (typeof callback === 'function') {
      // an interval that comes due while paused runs once when the page goes on, not once per tick
      var entry = { callback: callback, due: false };
      args[0] = function () {
        if (!paused) { return callback.apply(this, arguments); }
        if (!entry.due) { entry.due = true; intervalsDue.push(entry); }
      };
    }
    return nativeInterval.apply(window, args);
  };
  var contexts = [];
  ['AudioContext', 'webkitAudioContext'].forEach(function (name) {
    var Native = window[name];
    if (typeof Native !== 'function') return;
    var Wrapped = function () {
      var context = new (Function.prototype.bind.apply(Native, [null].concat(Array.prototype.slice.call(arguments))))();
      contexts.push(context);
      return context;
    };
    Wrapped.prototype = Native.prototype;
    window[name] = Wrapped;
  });
  var style = null;
  var mediaHeld = [];
  var contextsHeld = [];
  function pausePage() {
    if (paused) return;
    paused = true;
    if (!style && document.documentElement) {
      style = document.createElement('style');
      style.textContent = '*, *::before, *::after { animation-play-state: paused !important; transition: none !important; }';
    }
    if (style && document.documentElement) { document.documentElement.appendChild(style); }
    mediaHeld = [];
    Array.prototype.forEach.call(document.querySelectorAll('video, audio'), function (element) {
      if (!element.paused) { mediaHeld.push(element); element.pause(); }
    });
    contextsHeld = [];
    contexts.forEach(function (context) {
      if (context.state === 'running') { contextsHeld.push(context); context.suspend(); }
    });
  }
  function resumePage() {
    if (!paused) return;
    paused = false;
    if (style && style.parentNode) { style.parentNode.removeChild(style); }
    mediaHeld.forEach(function (element) { try { var p = element.play(); if (p && p.catch) p.catch(function () {}); } catch (e) {} });
    contextsHeld.forEach(function (context) { try { context.resume(); } catch (e) {} });
    var run = held;
    held = [];
    run.forEach(function (entry) {
      try { entry.callback.apply(entry.self, entry.args); } catch (e) { console.error(e); }
    });
    var due = intervalsDue;
    intervalsDue = [];
    due.forEach(function (entry) {
      entry.due = false;
      try { entry.callback(); } catch (e) { console.error(e); }
    });
  }

  // ---- files of the folders the user picked for "directory" properties, asked from the host
  function ask(what, property, done) {
    try {
      fetch(location.protocol + '//root/__lwe/' + what + '?property=' + encodeURIComponent(property))
        .then(function (response) { return response.json(); })
        .then(done, function () { done(null); });
    } catch (e) { done(null); }
  }

  Object.defineProperty(window, '__lwe', { value: {
    audio: function (values) { call(listeners.audio, values); },
    media: function (kind, event) { if (listeners[kind]) call(listeners[kind], event); },
    hasAudio: function () { return listeners.audio.length > 0; },
    setPaused: function (state) {
      var listener = window.wallpaperPropertyListener;
      var tell = function () {
        if (listener && typeof listener.setPaused === 'function') {
          try { listener.setPaused(state); } catch (e) { console.error(e); }
        }
      };
      // told first and then held; released first and then told
      if (state) { tell(); pausePage(); } else { resumePage(); tell(); }
    },
    files: function (property, added, removed) {
      var listener = window.wallpaperPropertyListener;
      if (!listener) return;
      try {
        if (removed.length && listener.userDirectoryFilesRemoved) { listener.userDirectoryFilesRemoved(property, removed); }
        if (added.length && listener.userDirectoryFilesAddedOrChanged) { listener.userDirectoryFilesAddedOrChanged(property, added); }
      } catch (e) { console.error(e); }
    }
  } });
  window.wallpaperRegisterAudioListener = function (f) { if (typeof f === 'function') listeners.audio.push(f); };
  window.wallpaperRegisterMediaStatusListener = function (f) { if (typeof f === 'function') listeners.status.push(f); };
  window.wallpaperRegisterMediaPropertiesListener = function (f) { if (typeof f === 'function') listeners.properties.push(f); };
  window.wallpaperRegisterMediaThumbnailListener = function (f) { if (typeof f === 'function') listeners.thumbnail.push(f); };
  window.wallpaperRegisterMediaPlaybackListener = function (f) { if (typeof f === 'function') listeners.playback.push(f); };
  window.wallpaperRegisterMediaTimelineListener = function (f) { if (typeof f === 'function') listeners.timeline.push(f); };
  window.wallpaperMediaIntegration = { PLAYBACK_STOPPED: 0, PLAYBACK_PLAYING: 1, PLAYBACK_PAUSED: 2 };
  // one file of the property's folder, picked at random: callback(propertyName, file)
  window.wallpaperRequestRandomFileForProperty = function (property, callback) {
    ask('random', String(property), function (answer) {
      if (typeof callback === 'function' && answer && answer.file) { callback(String(property), answer.file); }
    });
  };
  // used by Wallpaper Engine's own pages (its video player, its snapshots); nothing listens here
  window.wallpaperOnVideoEnded = function () {};
  window.wallpaperRequestTakeScreenshotResponse = function () {};
  window.wallpaperGetUtilities = function () { return {}; };
})();
)JS";
} // namespace WallpaperEngine::WebBrowser::CEF
