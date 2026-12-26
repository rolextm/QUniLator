/* vt11_stream_test.cpp: host test of the VT11 display stream (webvt11.cpp)

   Copyright (c) 2026, Hans Huebner
   MIT license, see webserver.hpp for the full text.

   Drives the real sender through a stubbed civetweb. The guest writes one
   START and then redraws from a looping display list, which is the case that
   leaves a display without any further START to synchronise on.
*/
#include <chrono>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <thread>
#include <vector>
#include "civetweb.h"
#include "webvt11.hpp"
#include "vt11_packet.hpp"

extern "C" void vt11_event_point(unsigned x, unsigned y, unsigned intensity);

struct client_t {
	vt11packet::Receiver receiver;
	unsigned points = 0;  // POINTS packets accepted in sequence
	unsigned errors = 0;  // packets the receiver refused
	unsigned skip = 0;    // sends to refuse, as a full buffer does
};

static std::mutex mutex;
static std::map<const mg_connection *, client_t> clients;
static mg_websocket_ready_handler on_ready;
static mg_websocket_close_handler on_close;

extern "C" void mg_set_websocket_handler(struct mg_context *, const char *uri,
		mg_websocket_connect_handler, mg_websocket_ready_handler ready,
		mg_websocket_data_handler, mg_websocket_close_handler close, void *) {
	if (!strcmp(uri, "/ws/vt11-events")) {
		on_ready = ready;
		on_close = close;
	}
}

extern "C" int mg_connection_writable(const struct mg_connection *conn) {
	std::lock_guard<std::mutex> lock(mutex);
	client_t &c = clients[conn];
	if (c.skip == 0)
		return 1;
	--c.skip;
	return 0;
}

extern "C" int mg_websocket_write(struct mg_connection *conn, int, const char *data,
		size_t len) {
	std::lock_guard<std::mutex> lock(mutex);
	client_t &c = clients[conn];
	std::vector<uint8_t> packet(data, data + len);
	try {
		c.receiver.receive(packet);
		if (packet[4] == vt11packet::POINTS)
			++c.points;
	} catch (const std::exception &) {
		++c.errors;
	}
	return (int) len;
}

static int failures = 0;
static void check(bool ok, const char *what) {
	printf("%s  %s\n", ok ? "PASS" : "FAIL", what);
	if (!ok)
		++failures;
}

static void redraw(unsigned passes) {
	for (unsigned p = 0; p < passes; p++) {
		for (unsigned i = 0; i < 100; i++)
			vt11_event_point(100 + i, 200, 7);
		vt11_event_flush();
		std::this_thread::sleep_for(std::chrono::milliseconds(15));
	}
	std::this_thread::sleep_for(std::chrono::milliseconds(50));
}

// POINTS packets a client took since the last call
static unsigned take(const mg_connection *conn) {
	std::lock_guard<std::mutex> lock(mutex);
	unsigned n = clients[conn].points;
	clients[conn].points = 0;
	return n;
}

int main() {
	char handles[2];
	mg_connection *a = reinterpret_cast<mg_connection *>(&handles[0]);
	mg_connection *b = reinterpret_cast<mg_connection *>(&handles[1]);

	webvt11_register(nullptr);
	webvt11_event_dpc_begin(false);
	redraw(3);

	on_ready(a, nullptr);
	redraw(20);
	check(take(a) > 0, "a display that joins after START shows the picture");

	on_ready(b, nullptr);
	redraw(20);
	check(take(b) > 0, "a second display shows the picture");
	check(take(a) > 0, "the first display keeps drawing when a second joins");

	{
		std::lock_guard<std::mutex> lock(mutex);
		clients[a].skip = 5;
	}
	redraw(40);
	check(take(a) > 0, "a display that fell behind resumes");
	check(take(b) > 0, "the other display draws throughout");

	webvt11_event_dpc_begin(true);
	redraw(10);
	check(take(a) > 0, "RESUME continues the picture");
	webvt11_event_dpc_begin(false);
	redraw(10);
	check(take(a) > 0, "START begins a new picture");

	check(clients[a].errors == 0 && clients[b].errors == 0,
			"every packet arrives in sequence");

	on_close(a, nullptr);
	on_close(b, nullptr);
	webvt11_shutdown();
	printf("vt11_stream_test: %d failures\n", failures);
	return failures != 0;
}
