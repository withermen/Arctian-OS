#ifndef ARCTIAN_WEBVIEW_H
#define ARCTIAN_WEBVIEW_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Opaque handle representing an embedded Firefox/Gecko WebView instance. */
typedef struct arctian_webview arctian_webview_t;

/** Lifecycle states for an arctian_webview_t instance. */
typedef enum {
    ARCTIAN_WV_IDLE = 0,
    ARCTIAN_WV_LOADING,
    ARCTIAN_WV_READY,
    ARCTIAN_WV_CLOSED,
    ARCTIAN_WV_ERROR
} arctian_webview_state_t;

/** Configuration options passed to arctian_webview_create(). */
typedef struct {
    const char *url;
    const char *html;
    size_t html_len;
    const char *title;
    const char *profile_id;
    int width;
    int height;
    int app_mode;
    int enable_webgl;
} arctian_webview_opts_t;

/**
 * Create a WebView instance, prepare its isolated Gecko profile, and
 * optionally launch the viewport if opts->url or opts->html is provided.
 * Returns NULL on fatal initialization error.
 */
arctian_webview_t *arctian_webview_create(const arctian_webview_opts_t *opts);

/**
 * Navigate the WebView to a URL. Restarts or updates the underlying
 * Firefox child process cleanly. Returns 0 on success, -1 on error.
 */
int arctian_webview_navigate(arctian_webview_t *wv, const char *url);

/**
 * Write an HTML document into the isolated profile and navigate to it.
 * If len == 0, strlen(html) is used. Returns 0 on success, -1 on error.
 */
int arctian_webview_load_html(arctian_webview_t *wv, const char *html, size_t len);

/**
 * Poll the WebView child process (non-blocking) and return the updated state.
 */
arctian_webview_state_t arctian_webview_poll(arctian_webview_t *wv);

/**
 * Block until the WebView closes or enters an error/idle state.
 * Returns 0 on clean exit, -1 on error.
 */
int arctian_webview_wait(arctian_webview_t *wv);

/**
 * Terminate any running Firefox child cleanly (SIGTERM + waitpid) and free
 * the WebView handle and its temporary profile directory.
 */
void arctian_webview_destroy(arctian_webview_t *wv);

/**
 * Convenience helper to open a URL in a WebView, wait for completion, and
 * destroy the handle. Returns 0 on success, -1 on error.
 */
int arctian_webview_open_url(const char *url, const char *title, int app_mode);

#ifdef __cplusplus
}
#endif

#endif /* ARCTIAN_WEBVIEW_H */
