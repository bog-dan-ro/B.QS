/*
 * uinputmouse -- a scripted absolute pointer for driving B.QS on the DRM/KMS
 * backend without a person at the machine.
 *
 * It creates a uinput device with absolute X/Y axes, three buttons and a wheel,
 * the shape of QEMU's USB tablet: udev tags it as a mouse, libinput reports
 * LIBINPUT_EVENT_POINTER_MOTION_ABSOLUTE, and B.QS's LibinputSeat scales that to
 * its output, so a position in the script is an output pixel -- no pointer
 * acceleration in between.  Build with `cc -O2 -o uinputmouse uinputmouse.c`,
 * run as root (it needs /dev/uinput).
 *
 * A second device, "B.QS uinputkeyboard", types: libinput classifies a device
 * by what it can do, so the keys live on one of their own.
 *
 * Commands, one per line on stdin:
 *   size W H                 the output size positions are in (default 1920 1080)
 *   move X Y [STEPS [MS]]    go to X,Y in STEPS events MS apart (default 1, 10)
 *   down|up|click [left|right|middle]
 *   wheel N                  N notches, positive is away from the user
 *   key NAME                 press and release a key: a-z, 0-9, enter, esc,
 *                            backspace, tab, space, up, down, left, right, home,
 *                            end, shift, ctrl, alt, meta, menu, print, f1-f12
 *   keydown|keyup NAME       hold or let go of one, e.g. "keydown meta"
 *   type TEXT                letters, digits, space and . , - / (capitals with shift)
 *   sleep MS
 *   mark TEXT                print "mark <monotonic ms> TEXT", to line up with logs
 * Blank lines and lines starting with # are ignored.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/uinput.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define AXIS_MAX 65535

static int fd = -1;
static int keyboard_fd = -1;
static int width = 1920, height = 1080;
static int cur_x, cur_y;

static void sleep_ms(long ms);

static void emit_to(int device, int type, int code, int value)
{
	struct input_event ev;

	memset(&ev, 0, sizeof(ev));
	ev.type = type;
	ev.code = code;
	ev.value = value;
	if (write(device, &ev, sizeof(ev)) != sizeof(ev)) {
		perror("uinputmouse: write");
		exit(1);
	}
}

static void emit(int type, int code, int value)
{
	emit_to(fd, type, code, value);
}

static void sync_report(void)
{
	emit(EV_SYN, SYN_REPORT, 0);
}

static const struct {
	const char *name;
	int code;
} key_names[] = {
	{ "enter", KEY_ENTER }, { "esc", KEY_ESC }, { "backspace", KEY_BACKSPACE },
	{ "tab", KEY_TAB }, { "space", KEY_SPACE }, { "up", KEY_UP }, { "down", KEY_DOWN },
	{ "left", KEY_LEFT }, { "right", KEY_RIGHT }, { "home", KEY_HOME }, { "end", KEY_END },
	{ "shift", KEY_LEFTSHIFT }, { "ctrl", KEY_LEFTCTRL }, { "alt", KEY_LEFTALT },
	{ "meta", KEY_LEFTMETA }, { "menu", KEY_COMPOSE }, { "print", KEY_SYSRQ },
	{ ".", KEY_DOT }, { ",", KEY_COMMA }, { "-", KEY_MINUS }, { "/", KEY_SLASH },
	{ "f1", KEY_F1 }, { "f2", KEY_F2 }, { "f3", KEY_F3 }, { "f4", KEY_F4 },
	{ "f5", KEY_F5 }, { "f6", KEY_F6 }, { "f7", KEY_F7 }, { "f8", KEY_F8 },
	{ "f9", KEY_F9 }, { "f10", KEY_F10 }, { "f11", KEY_F11 }, { "f12", KEY_F12 },
};

/* The evdev codes of the letter keys follow the QWERTY rows, not the alphabet. */
static const int letter_codes[26] = {
	KEY_A, KEY_B, KEY_C, KEY_D, KEY_E, KEY_F, KEY_G, KEY_H, KEY_I, KEY_J, KEY_K, KEY_L, KEY_M,
	KEY_N, KEY_O, KEY_P, KEY_Q, KEY_R, KEY_S, KEY_T, KEY_U, KEY_V, KEY_W, KEY_X, KEY_Y, KEY_Z,
};

static int key_code(const char *name)
{
	size_t i;

	if (name[0] >= 'a' && name[0] <= 'z' && !name[1])
		return letter_codes[name[0] - 'a'];
	if (name[0] >= '1' && name[0] <= '9' && !name[1])
		return KEY_1 + name[0] - '1';
	if (!strcmp(name, "0"))
		return KEY_0;
	for (i = 0; i < sizeof(key_names) / sizeof(key_names[0]); i++) {
		if (!strcmp(name, key_names[i].name))
			return key_names[i].code;
	}
	return -1;
}

static void key_event(int code, int pressed)
{
	emit_to(keyboard_fd, EV_KEY, code, pressed);
	emit_to(keyboard_fd, EV_SYN, SYN_REPORT, 0);
}

static void tap(int code)
{
	key_event(code, 1);
	sleep_ms(20);
	key_event(code, 0);
	sleep_ms(20);
}

static void sleep_ms(long ms)
{
	struct timespec ts = { ms / 1000, (ms % 1000) * 1000000L };

	while (nanosleep(&ts, &ts) && errno == EINTR)
		;
}

/* libinput scales an axis as (value - min) * size / (max - min + 1); the
 * smallest value that lands on pixel p is ceil(p * 65536 / size). */
static int axis_value(int pixel, int size)
{
	long long v = ((long long)pixel * (AXIS_MAX + 1) + size - 1) / size;

	return v > AXIS_MAX ? AXIS_MAX : (int)v;
}

static void move_to(int x, int y)
{
	emit(EV_ABS, ABS_X, axis_value(x, width));
	emit(EV_ABS, ABS_Y, axis_value(y, height));
	sync_report();
	cur_x = x;
	cur_y = y;
}

static int button_code(const char *name)
{
	if (!name || !*name || !strcmp(name, "left"))
		return BTN_LEFT;
	if (!strcmp(name, "right"))
		return BTN_RIGHT;
	if (!strcmp(name, "middle"))
		return BTN_MIDDLE;
	fprintf(stderr, "uinputmouse: unknown button '%s'\n", name);
	exit(1);
}

static long now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}

static void setup(void)
{
	struct uinput_setup us;
	struct uinput_abs_setup abs;
	int axis;

	fd = open("/dev/uinput", O_WRONLY | O_NONBLOCK);
	if (fd < 0) {
		perror("uinputmouse: /dev/uinput");
		exit(1);
	}
	ioctl(fd, UI_SET_EVBIT, EV_KEY);
	ioctl(fd, UI_SET_KEYBIT, BTN_LEFT);
	ioctl(fd, UI_SET_KEYBIT, BTN_RIGHT);
	ioctl(fd, UI_SET_KEYBIT, BTN_MIDDLE);
	ioctl(fd, UI_SET_EVBIT, EV_REL);
	ioctl(fd, UI_SET_RELBIT, REL_WHEEL);
	ioctl(fd, UI_SET_EVBIT, EV_ABS);
	for (axis = ABS_X; axis <= ABS_Y; axis++) {
		memset(&abs, 0, sizeof(abs));
		abs.code = axis;
		abs.absinfo.minimum = 0;
		abs.absinfo.maximum = AXIS_MAX;
		if (ioctl(fd, UI_ABS_SETUP, &abs)) {
			perror("uinputmouse: UI_ABS_SETUP");
			exit(1);
		}
	}
	memset(&us, 0, sizeof(us));
	us.id.bustype = BUS_VIRTUAL;
	us.id.vendor = 0x1234;
	us.id.product = 0x5678;
	snprintf(us.name, sizeof(us.name), "B.QS uinputmouse");
	if (ioctl(fd, UI_DEV_SETUP, &us) || ioctl(fd, UI_DEV_CREATE)) {
		perror("uinputmouse: UI_DEV_CREATE");
		exit(1);
	}

	keyboard_fd = open("/dev/uinput", O_WRONLY | O_NONBLOCK);
	if (keyboard_fd < 0) {
		perror("uinputmouse: /dev/uinput");
		exit(1);
	}
	ioctl(keyboard_fd, UI_SET_EVBIT, EV_KEY);
	for (axis = KEY_ESC; axis <= KEY_F12; axis++)
		ioctl(keyboard_fd, UI_SET_KEYBIT, axis);
	ioctl(keyboard_fd, UI_SET_KEYBIT, KEY_SYSRQ);
	ioctl(keyboard_fd, UI_SET_KEYBIT, KEY_HOME);
	ioctl(keyboard_fd, UI_SET_KEYBIT, KEY_END);
	ioctl(keyboard_fd, UI_SET_KEYBIT, KEY_UP);
	ioctl(keyboard_fd, UI_SET_KEYBIT, KEY_DOWN);
	ioctl(keyboard_fd, UI_SET_KEYBIT, KEY_LEFT);
	ioctl(keyboard_fd, UI_SET_KEYBIT, KEY_RIGHT);
	ioctl(keyboard_fd, UI_SET_KEYBIT, KEY_LEFTMETA);
	ioctl(keyboard_fd, UI_SET_KEYBIT, KEY_COMPOSE);
	memset(&us, 0, sizeof(us));
	us.id.bustype = BUS_VIRTUAL;
	us.id.vendor = 0x1234;
	us.id.product = 0x5679;
	snprintf(us.name, sizeof(us.name), "B.QS uinputkeyboard");
	if (ioctl(keyboard_fd, UI_DEV_SETUP, &us) || ioctl(keyboard_fd, UI_DEV_CREATE)) {
		perror("uinputmouse: UI_DEV_CREATE keyboard");
		exit(1);
	}
	/* udev and the compositor's libinput have to see the new devices before
	 * their first event means anything. */
	sleep_ms(1500);
}

int main(void)
{
	char line[512];

	setup();
	while (fgets(line, sizeof(line), stdin)) {
		char cmd[32] = "", arg[480] = "";
		int a = 0, b = 0, c = 1, d = 10;
		char *text;

		line[strcspn(line, "\n")] = 0;
		if (!line[0] || line[0] == '#')
			continue;
		sscanf(line, "%31s", cmd);
		if (!strcmp(cmd, "size") && sscanf(line, "%*s %d %d", &a, &b) == 2) {
			width = a;
			height = b;
		} else if (!strcmp(cmd, "move") && sscanf(line, "%*s %d %d %d %d", &a, &b, &c, &d) >= 2) {
			int x0 = cur_x, y0 = cur_y, i;

			if (c < 1)
				c = 1;
			for (i = 1; i <= c; i++) {
				move_to(x0 + (a - x0) * i / c, y0 + (b - y0) * i / c);
				if (i < c)
					sleep_ms(d);
			}
		} else if (!strcmp(cmd, "down") || !strcmp(cmd, "up") || !strcmp(cmd, "click")) {
			int code;

			sscanf(line, "%*s %479s", arg);
			code = button_code(arg);
			if (strcmp(cmd, "up")) {
				emit(EV_KEY, code, 1);
				sync_report();
			}
			if (!strcmp(cmd, "click"))
				sleep_ms(60);
			if (strcmp(cmd, "down")) {
				emit(EV_KEY, code, 0);
				sync_report();
			}
		} else if (!strcmp(cmd, "wheel") && sscanf(line, "%*s %d", &a) == 1) {
			int i, step = a < 0 ? -1 : 1;

			for (i = 0; i != a; i += step) {
				emit(EV_REL, REL_WHEEL, step);
				sync_report();
				sleep_ms(30);
			}
		} else if ((!strcmp(cmd, "key") || !strcmp(cmd, "keydown") || !strcmp(cmd, "keyup"))
			   && sscanf(line, "%*s %479s", arg) == 1) {
			int code = key_code(arg);

			if (code < 0) {
				fprintf(stderr, "uinputmouse: unknown key '%s'\n", arg);
				return 1;
			}
			if (!strcmp(cmd, "key"))
				tap(code);
			else
				key_event(code, !strcmp(cmd, "keydown"));
		} else if (!strcmp(cmd, "type")) {
			text = line + strlen("type");
			if (*text == ' ')
				text++;
			for (; *text; text++) {
				char lower[2] = { *text, 0 };
				int shifted = *text >= 'A' && *text <= 'Z';
				int code;

				if (shifted)
					lower[0] = *text - 'A' + 'a';
				code = lower[0] == ' ' ? KEY_SPACE : key_code(lower);
				if (code < 0) {
					fprintf(stderr, "uinputmouse: cannot type '%c'\n", *text);
					return 1;
				}
				if (shifted)
					key_event(KEY_LEFTSHIFT, 1);
				tap(code);
				if (shifted)
					key_event(KEY_LEFTSHIFT, 0);
			}
		} else if (!strcmp(cmd, "sleep") && sscanf(line, "%*s %d", &a) == 1) {
			sleep_ms(a);
		} else if (!strcmp(cmd, "mark")) {
			text = line + strlen("mark");
			while (*text == ' ')
				text++;
			printf("mark %ld %s\n", now_ms(), text);
			fflush(stdout);
		} else {
			fprintf(stderr, "uinputmouse: cannot parse '%s'\n", line);
			return 1;
		}
	}
	ioctl(keyboard_fd, UI_DEV_DESTROY);
	close(keyboard_fd);
	ioctl(fd, UI_DEV_DESTROY);
	close(fd);
	return 0;
}
