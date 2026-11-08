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
  Object.defineProperty(window, '__lwe', { value: {
    audio: function (values) { call(listeners.audio, values); },
    media: function (kind, event) { if (listeners[kind]) call(listeners[kind], event); },
    hasAudio: function () { return listeners.audio.length > 0; }
  } });
  window.wallpaperRegisterAudioListener = function (f) { if (typeof f === 'function') listeners.audio.push(f); };
  window.wallpaperRegisterMediaStatusListener = function (f) { if (typeof f === 'function') listeners.status.push(f); };
  window.wallpaperRegisterMediaPropertiesListener = function (f) { if (typeof f === 'function') listeners.properties.push(f); };
  window.wallpaperRegisterMediaThumbnailListener = function (f) { if (typeof f === 'function') listeners.thumbnail.push(f); };
  window.wallpaperRegisterMediaPlaybackListener = function (f) { if (typeof f === 'function') listeners.playback.push(f); };
  window.wallpaperRegisterMediaTimelineListener = function (f) { if (typeof f === 'function') listeners.timeline.push(f); };
  window.wallpaperMediaIntegration = { PLAYBACK_STOPPED: 0, PLAYBACK_PLAYING: 1, PLAYBACK_PAUSED: 2 };
})();
)JS";
} // namespace WallpaperEngine::WebBrowser::CEF
