/*
 * popupreuse -- what a Qt combobox does to its compositor: show an xdg_popup,
 * then dismiss it by destroying the xdg_popup and its xdg_surface while
 * KEEPING the wl_surface for the next show, and carry on drawing the parent.
 * A compositor that holds the popup role past its destruction reads freed
 * memory on the next frame.  Runs `cycles` open/close cycles.
 *
 * QtWaylandCompositor 6.11 deletes the QWaylandXdgPopup on xdg_popup.destroy
 * (6.10 did not), so this only bites against a 6.11 compositor.  Run it
 * against B.QS with freed memory poisoned so a stale read cannot pass by luck:
 *
 *   MALLOC_PERTURB_=85 bqs ... --wayland-socket-name S &
 *   WAYLAND_DISPLAY=S ./popupreuse 20
 *
 * Build:
 *   X=/usr/share/wayland-protocols/stable/xdg-shell/xdg-shell.xml
 *   wayland-scanner client-header $X xdg-shell-client-protocol.h
 *   wayland-scanner private-code $X xdg-shell-protocol.c
 *   cc -O1 -g -o popupreuse popupreuse.c xdg-shell-protocol.c \
 *      $(pkg-config --cflags --libs wayland-client)
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <wayland-client.h>
#include "xdg-shell-client-protocol.h"

static struct wl_compositor *comp;
static struct wl_shm *shm;
static struct xdg_wm_base *wm;
static int configured;

static void wm_ping(void *d, struct xdg_wm_base *b, uint32_t serial)
{
	(void)d;
	xdg_wm_base_pong(b, serial);
}
static const struct xdg_wm_base_listener wm_listener = { wm_ping };

static void reg_global(void *d, struct wl_registry *r, uint32_t name,
		       const char *iface, uint32_t ver)
{
	(void)d; (void)ver;
	if (!strcmp(iface, "wl_compositor"))
		comp = wl_registry_bind(r, name, &wl_compositor_interface, 4);
	else if (!strcmp(iface, "wl_shm"))
		shm = wl_registry_bind(r, name, &wl_shm_interface, 1);
	else if (!strcmp(iface, "xdg_wm_base")) {
		wm = wl_registry_bind(r, name, &xdg_wm_base_interface, 1);
		xdg_wm_base_add_listener(wm, &wm_listener, NULL);
	}
}
static void reg_remove(void *d, struct wl_registry *r, uint32_t name)
{
	(void)d; (void)r; (void)name;
}
static const struct wl_registry_listener reg_listener = { reg_global, reg_remove };

static void surf_configure(void *d, struct xdg_surface *s, uint32_t serial)
{
	(void)d;
	xdg_surface_ack_configure(s, serial);
	configured = 1;
}
static const struct xdg_surface_listener surf_listener = { surf_configure };

static void top_configure(void *d, struct xdg_toplevel *t, int32_t w, int32_t h,
			  struct wl_array *a)
{
	(void)d; (void)t; (void)w; (void)h; (void)a;
}
static void top_close(void *d, struct xdg_toplevel *t)
{
	(void)d; (void)t;
}
static const struct xdg_toplevel_listener top_listener = { top_configure, top_close };

static void pop_configure(void *d, struct xdg_popup *p, int32_t x, int32_t y,
			  int32_t w, int32_t h)
{
	(void)d; (void)p; (void)x; (void)y; (void)w; (void)h;
}
static void pop_done(void *d, struct xdg_popup *p)
{
	(void)d; (void)p;
}
static const struct xdg_popup_listener pop_listener = { pop_configure, pop_done };

static struct wl_buffer *make_buffer(int w, int h, uint32_t colour)
{
	int stride = w * 4, size = stride * h;
	int fd = memfd_create("popupreuse", 0);
	uint32_t *px;
	struct wl_shm_pool *pool;
	struct wl_buffer *buf;

	if (fd < 0 || ftruncate(fd, size))
		exit(1);
	px = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	for (int i = 0; i < w * h; i++)
		px[i] = colour;
	munmap(px, size);
	pool = wl_shm_create_pool(shm, fd, size);
	buf = wl_shm_pool_create_buffer(pool, 0, w, h, stride, WL_SHM_FORMAT_XRGB8888);
	wl_shm_pool_destroy(pool);
	close(fd);
	return buf;
}

static void wait_configured(struct wl_display *dpy)
{
	configured = 0;
	while (!configured && wl_display_dispatch(dpy) >= 0)
		;
}

/* Redraw the parent a few times so the compositor renders frames. */
static void draw_parent(struct wl_display *dpy, struct wl_surface *s,
			struct wl_buffer *b, int frames)
{
	for (int i = 0; i < frames; i++) {
		wl_surface_attach(s, b, 0, 0);
		wl_surface_damage(s, 0, 0, 200, 200);
		wl_surface_commit(s);
		wl_display_roundtrip(dpy);
		usleep(20000);
	}
}

int main(int argc, char **argv)
{
	int cycles = argc > 1 ? atoi(argv[1]) : 20;
	struct wl_display *dpy = wl_display_connect(NULL);
	struct wl_surface *top_s, *pop_s;
	struct xdg_surface *top_xs;
	struct xdg_toplevel *top;
	struct wl_buffer *top_b, *pop_b;

	if (!dpy) {
		fprintf(stderr, "no Wayland display\n");
		return 1;
	}
	wl_registry_add_listener(wl_display_get_registry(dpy), &reg_listener, NULL);
	wl_display_roundtrip(dpy);
	if (!comp || !shm || !wm) {
		fprintf(stderr, "missing globals\n");
		return 1;
	}

	top_s = wl_compositor_create_surface(comp);
	top_xs = xdg_wm_base_get_xdg_surface(wm, top_s);
	xdg_surface_add_listener(top_xs, &surf_listener, NULL);
	top = xdg_surface_get_toplevel(top_xs);
	xdg_toplevel_add_listener(top, &top_listener, NULL);
	xdg_toplevel_set_title(top, "popupreuse");
	wl_surface_commit(top_s);
	wait_configured(dpy);
	top_b = make_buffer(200, 200, 0xff3060a0);
	pop_b = make_buffer(100, 60, 0xffd0d0d0);
	draw_parent(dpy, top_s, top_b, 5);

	/* The same wl_surface for every show, exactly as Qt keeps it. */
	pop_s = wl_compositor_create_surface(comp);
	for (int c = 0; c < cycles; c++) {
		struct xdg_positioner *pos = xdg_wm_base_create_positioner(wm);
		struct xdg_surface *pop_xs;
		struct xdg_popup *pop;

		xdg_positioner_set_size(pos, 100, 60);
		xdg_positioner_set_anchor_rect(pos, 20, 20, 10, 10);
		pop_xs = xdg_wm_base_get_xdg_surface(wm, pop_s);
		xdg_surface_add_listener(pop_xs, &surf_listener, NULL);
		pop = xdg_surface_get_popup(pop_xs, top_xs, pos);
		xdg_popup_add_listener(pop, &pop_listener, NULL);
		xdg_positioner_destroy(pos);
		wl_surface_commit(pop_s);
		wait_configured(dpy);
		wl_surface_attach(pop_s, pop_b, 0, 0);
		wl_surface_damage(pop_s, 0, 0, 100, 60);
		wl_surface_commit(pop_s);
		draw_parent(dpy, top_s, top_b, 3);

		/* "An item was selected": the popup goes, the surface stays. */
		xdg_popup_destroy(pop);
		xdg_surface_destroy(pop_xs);
		wl_surface_attach(pop_s, NULL, 0, 0);
		wl_surface_commit(pop_s);
		draw_parent(dpy, top_s, top_b, 5);
		printf("cycle %d done\n", c + 1);
		fflush(stdout);
	}
	wl_surface_destroy(pop_s);
	draw_parent(dpy, top_s, top_b, 3);
	printf("PASS: %d popup cycles, compositor still answering\n", cycles);
	return 0;
}
