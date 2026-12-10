#ifndef ARCTIAN_CORE_SHELL_H
#define ARCTIAN_CORE_SHELL_H

/* Headless (UI/LVGL-free) interactive serial + console shell fallback.
 * Invoked by kernel_plus when the optional desktop module is absent
 * or fails to load. */
void core_headless_shell(void);

#endif /* ARCTIAN_CORE_SHELL_H */
