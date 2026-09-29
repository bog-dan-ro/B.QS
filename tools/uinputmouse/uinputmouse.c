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
 * Commands, one per line on stdin:
 *   size W H                 the output size positions are in (default 1920 1080)
 *   move X Y [STEPS [MS]]    go to X,Y in STEPS events MS apart (default 1, 10)
 *   down|up|click [left|right|middle]
 *   wheel N                  N notches, positive is away from the user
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
static int width = 1920, height = 1080;
static int cur_x, cur_y;

static void emit(int type, int code, int value)
{
	struct input_event ev;

	memset(&ev, 0, sizeof(ev));
	ev.type = type;
	ev.code = code;
	ev.value = value;
	if (write(fd, &ev, sizeof(ev)) != sizeof(ev)) {
		perror("uinputmouse: write");
		exit(1);
	}
}

static void sync_report(void)
{
	emit(EV_SYN, SYN_REPORT, 0);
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
	/* udev and the compositor's libinput have to see the new device before
	 * its first event means anything. */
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
	ioctl(fd, UI_DEV_DESTROY);
	close(fd);
	return 0;
}
