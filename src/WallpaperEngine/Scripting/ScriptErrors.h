#pragma once

#include "quickjs.h"

namespace WallpaperEngine::Scripting {
/**
 * Fail a native script callback with a real exception. Returning JS_EXCEPTION without throwing
 * leaves nothing pending, so the engine logged "[uninitialized]" and the caller (often a text or
 * layer update()) aborted without saying which call failed.
 */
inline JSValue scriptError (JSContext* ctx, const char* where) {
    if (JS_HasException (ctx)) {
	return JS_EXCEPTION;
    }

    return JS_ThrowInternalError (ctx, "%s: not supported by linux-wallpaperengine or invalid call", where);
}
} // namespace WallpaperEngine::Scripting
