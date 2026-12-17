// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "platform/Threads.hpp"

#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <mutex>
#include <stop_token>
#include <string>
#include <thread>

#include <dbus/dbus.h>
#include <pthread.h>
#include <sys/resource.h>
#include <unistd.h>

namespace platform
{

// Only the system's rtkit service may raise priorities for a normal user. It is asked directly: SDL goes through the
// desktop portal instead, which refuses on some systems.
class RtKit final
{
public:
	RtKit() : _thread([this](std::stop_token stop) { Run(stop); }) {}

	// A request goes through a thread of its own, because an answer can take long and the new thread has work to do
	void Request(pid_t threadId, base::ThreadPriority priority)
	{
		{
			const std::scoped_lock lock(_mutex);
			_requests.push_back({threadId, priority});
		}
		_hasRequest.notify_one();
	}

private:
	struct PriorityRequest
	{
		pid_t threadId = 0;
		base::ThreadPriority priority = base::ThreadPriority::Normal;
	};

	// The highest that rtkit's default settings allow are nice -15 and realtime 20
	static constexpr dbus_int32_t kRaisedNiceLevel = -10;
	static constexpr dbus_uint32_t kRealtimePriority = 10;
	// rtkit demands a limit of at most this for a realtime thread's work between two sleeps
	static constexpr rlim_t kMaxRealtimeMicroseconds = 200'000;
	static constexpr int kTimeoutMilliseconds = 2000;

	void Run(std::stop_token stop)
	{
		SetUpThread("rtkit", base::ThreadPriority::Normal);
		std::unique_lock lock(_mutex);
		while (_hasRequest.wait(lock, stop, [this] { return !_requests.empty(); }))
		{
			const PriorityRequest request = _requests.front();
			_requests.pop_front();
			lock.unlock();
			Send(request);
			lock.lock();
		}
		Disconnect();
	}

	void Send(const PriorityRequest& request)
	{
		DBusError error = DBUS_ERROR_INIT;
		if (_connection == nullptr)
		{
			// Private, so that closing it doesn't affect SDL's own connection
			_connection = dbus_bus_get_private(DBUS_BUS_SYSTEM, &error);
			if (_connection == nullptr)
			{
				ReportRefusal(error);
				return;
			}
			dbus_connection_set_exit_on_disconnect(_connection, FALSE);
		}

		const bool isRealtime = request.priority == base::ThreadPriority::Realtime;
		if (isRealtime)
		{
			const rlimit limit = {.rlim_cur = kMaxRealtimeMicroseconds, .rlim_max = kMaxRealtimeMicroseconds};
			setrlimit(RLIMIT_RTTIME, &limit);
		}
		DBusMessage* const message = dbus_message_new_method_call("org.freedesktop.RealtimeKit1",
			"/org/freedesktop/RealtimeKit1", "org.freedesktop.RealtimeKit1",
			isRealtime ? "MakeThreadRealtimeWithPID" : "MakeThreadHighPriorityWithPID");
		const dbus_uint64_t processId = static_cast<dbus_uint64_t>(getpid());
		const dbus_uint64_t threadId = static_cast<dbus_uint64_t>(request.threadId);
		if (isRealtime)
			dbus_message_append_args(message, DBUS_TYPE_UINT64, &processId, DBUS_TYPE_UINT64, &threadId,
				DBUS_TYPE_UINT32, &kRealtimePriority, DBUS_TYPE_INVALID);
		else
			dbus_message_append_args(message, DBUS_TYPE_UINT64, &processId, DBUS_TYPE_UINT64, &threadId,
				DBUS_TYPE_INT32, &kRaisedNiceLevel, DBUS_TYPE_INVALID);

		DBusMessage* const reply =
			dbus_connection_send_with_reply_and_block(_connection, message, kTimeoutMilliseconds, &error);
		if (reply != nullptr)
			dbus_message_unref(reply);
		else
			ReportRefusal(error);
		dbus_message_unref(message);
	}

	// Once is enough: the reason is the same for every thread
	void ReportRefusal(DBusError& error)
	{
		if (!_hasReported)
			std::fprintf(stderr, "imsdr: thread priorities stay normal: %s\n", error.message);
		_hasReported = true;
		dbus_error_free(&error);
	}

	void Disconnect()
	{
		if (_connection == nullptr)
			return;
		dbus_connection_close(_connection);
		dbus_connection_unref(_connection);
		_connection = nullptr;
	}

	std::mutex _mutex;
	std::condition_variable_any _hasRequest;
	std::deque<PriorityRequest> _requests;

	// Only its own thread uses these
	DBusConnection* _connection = nullptr;
	bool _hasReported = false;

	std::jthread _thread;
};

void SetUpThread(std::string_view name, base::ThreadPriority priority)
{
	// The system's limit is 15 characters
	pthread_setname_np(pthread_self(), std::string(name.substr(0, 15)).c_str());
	if (priority == base::ThreadPriority::Normal)
		return;
	static RtKit rtKit;
	rtKit.Request(gettid(), priority);
}

} // namespace platform
