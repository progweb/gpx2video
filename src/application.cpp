
#include <string.h>
#include <getopt.h>
#include <errno.h>
#include <limits.h>
#include <signal.h>
#include <unistd.h>
#include <sys/wait.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/resource.h>
#include <sys/signalfd.h>
#include <filesystem>

extern "C" {
#include <event2/event.h>
}

#include "log_i.h"
#include "version.h"
#include "application.h"


bool GPXApplication::Task::start(void) {
//	printf("Task '%s' starting...\n", name().c_str());

	is_running_ = true;

	return true;
}

bool GPXApplication::Task::stop(void) {
//	printf("Task '%s' stopping...\n", name().c_str());

	is_running_ = false;

	return true;
};


void GPXApplication::Task::go(void) {
//	printf("Task '%s' exec requested\n", name().c_str());

//	if (!is_running_)
		app_.perform(ActionStart);
//	else
//		log_warn("Task is yet running!");
}


void GPXApplication::Task::schedule(void) {
//	printf("Task '%s' squeduling...\n", name().c_str());

	if (is_running_)
		app_.perform(ActionPerform);
//	else
//		log_warn("Task '%s' isn't running!", name().c_str());
}


void GPXApplication::Task::complete(void) {
//	printf("Task '%s' completed\n", name().c_str());

	if (is_running_)
		app_.perform(ActionStop);
	else
		log_warn("Task '%s' isn't running!", name().c_str());
}

void GPXApplication::Task::finish(void) {
//	printf("Task '%s' finish\n", name().c_str());

	if (is_running_)
		app_.perform(Task::ActionExit);
	else
		log_warn("Task '%s' isn't running!", name().c_str());
}

void GPXApplication::Task::reset(void) {
//	printf("Task '%s' reset\n", name().c_str());

	is_running_ = false;
}


void GPXApplication::Task::restore(void) {
//	printf("Task '%s' restore\n", name().c_str());

	is_suspended_ = false;
}


void GPXApplication::Task::suspend(void) {
//	printf("Task '%s' suspend\n", name().c_str());

	is_suspended_ = true;
}


GPXApplication::GPXApplication(struct event_base *evbase) 
	: evbase_(evbase) { 
	log_call();

//	setLogLevel(AV_LOG_INFO);
	setLogLevel(0);
	setProgressInfo(false);

	setCommand(GPXApplication::CommandNull);

	init();
}


GPXApplication::~GPXApplication() {
	log_call();

	// Signal event
	if (ev_signal_) {
		event_del(ev_signal_);
		event_free(ev_signal_);
	}
}


void GPXApplication::setLogLevel(int level) {
	log_call();

	(void) level;
}


void GPXApplication::setLogQuiet(bool enable) {
	log_call();

	if (enable)
		fclose(stderr);
}


bool GPXApplication::progressInfo(void) {
	log_call();

	return progress_info_;
}


void GPXApplication::setProgressInfo(bool enable) {
	log_call();

	progress_info_ = enable;
}


const std::string GPXApplication::version(void) {
	log_call();

	return GPX2VIDEO_VERSION;
}


GPXApplication::Settings& GPXApplication::settings(void) {
	return settings_;
}


void GPXApplication::setSettings(const GPXApplication::Settings &settings) {
	settings_ = settings;
}


std::string GPXApplication::assets(const std::string &path) {
	log_call();

	ssize_t len;

	struct stat sb;

	std::string exepath;
	std::string fullpath;
	std::string assets = "/assets/" + path;

	char buff[PATH_MAX];

	len = ::readlink("/proc/self/exe", buff, sizeof(buff) - 1);
	if (len != -1) {
		buff[len] = '\0';

		exepath = std::filesystem::path(buff).parent_path();

		// <builddir>/tools/assets/<path>
		// <builddir>/gtk/assets/<path>
		fullpath = exepath + assets;
		if (::stat(fullpath.c_str(), &sb) == 0 && S_ISDIR(sb.st_mode))
			return fullpath;

		// <builddir>/assets/<path>
		exepath = std::filesystem::path(exepath).parent_path();
		fullpath = exepath + assets;
		if (::stat(fullpath.c_str(), &sb) == 0 && S_ISDIR(sb.st_mode))
			return fullpath;

		// gpupx2video: <sourcedir>/assets/<path>
		exepath = std::filesystem::path(exepath).parent_path();
		fullpath = exepath + assets;
		if (::stat(fullpath.c_str(), &sb) == 0 && S_ISDIR(sb.st_mode))
			return fullpath;

		// gpx2video-gtk <sourcedir>/assets/<path>
		fullpath = exepath + "/gtk" + assets;
		if (::stat(fullpath.c_str(), &sb) == 0 && S_ISDIR(sb.st_mode))
			return fullpath;
	}

	// $HOME/.local/share/gpx2video/<path>
	fullpath = std::getenv("HOME") + std::string("/.gpx2video/" + path);
	if (::stat(fullpath.c_str(), &sb) == 0 && S_ISDIR(sb.st_mode))
		return fullpath;

	// /usr/share/gpx2video/<path>
	fullpath = "/usr/share/gpx2video/" + path;
	if (::stat(fullpath.c_str(), &sb) == 0 && S_ISDIR(sb.st_mode))
		return fullpath;

	log_warn("Assets path not found!");

	// Default
	return "." + assets;
}


std::string GPXApplication::locale(void) {
	log_call();

	char buff[PATH_MAX];

	ssize_t len;

	struct stat sb;

	std::string exepath;
	std::string fullpath;
	std::string locale = "/po/locale";

	len = ::readlink("/proc/self/exe", buff, sizeof(buff) - 1);
	if (len != -1) {
		buff[len] = '\0';

		exepath = std::filesystem::path(buff).parent_path();

		// <builddir>/po/locale
		fullpath = exepath + locale;
		if (::stat(fullpath.c_str(), &sb) == 0 && S_ISDIR(sb.st_mode))
			return fullpath;

		// <builddir>/../po/locale
		fullpath = exepath + "/.." + locale;
		if (::stat(fullpath.c_str(), &sb) == 0 && S_ISDIR(sb.st_mode))
			return fullpath;
	}

	// /usr/share/locale (default path)
	fullpath = "/usr/share/locale";
	if (::stat(fullpath.c_str(), &sb) == 0 && S_ISDIR(sb.st_mode))
		return fullpath;

	log_warn("Locale path not found!");

	// Default
	return "." + locale;
}


void GPXApplication::perform(enum Task::Action action) {
	int32_t info;

	info = (int32_t) action;

	if (write(pipe_out_, &info, sizeof(info)) < 0)
		log_error("Action perform failure, errno=%d, %s", errno, std::strerror(errno));
}


void GPXApplication::run(enum Task::Action action) {
	Task *task;

	if (tasks_.empty())
		goto done;

	switch (action) {
	case Task::ActionStart:
		task = tasks_.front();
		if (task->is_suspended())
			goto abort;
		if (task->start() == true)
			perform(Task::ActionPerform);
		else
			perform(Task::ActionStop);
		break;

	case Task::ActionPerform:
		task = tasks_.front();
		task->run();
		break;

	case Task::ActionStop:
		task = tasks_.front();
		task->stop();

		tasks_.pop_front();

		perform(Task::ActionStart);
		break;

	case Task::ActionExit:
		task = tasks_.front();
		task->stop();

		tasks_.pop_front();
		loopexit();
		break;

	default:
		break;
	}

abort:
	return;

done:
	abort();
}


void GPXApplication::exec(void) {
	perform(Task::ActionStart);
	loop();
}


void GPXApplication::abort(void) {
	// Before loop exit, stop the current task
	if (!tasks_.empty()) {
		Task *task = tasks_.front();

		task->stop();
	}

	loopexit();
}


void GPXApplication::sighandler(int sfd, short kind, void *data) {
	GPXApplication *app = (GPXApplication *) data;

	log_call();

	(void) sfd;
	(void) kind;

	app->abort();
}


void GPXApplication::pipehandler(int sfd, short kind, void *data) {
	int32_t info;

	size_t bytes;

	GPXApplication *app = (GPXApplication *) data;

	log_call();

	(void) sfd;
	(void) kind;

	bytes = read(app->pipe_in_, &info, sizeof(info));

	(void) bytes;

	app->run((enum GPXApplication::Task::Action) info);
}


void GPXApplication::init(void) {
	int error;

	int fds[2];

	log_call();

	ev_signal_ = NULL;

	if (!evbase_)
		return;

	// Create pipe to schedule tasks
	error = pipe(fds);

	if (error == -1) {
		log_error("Unable to create pipe");
		return;
	}

	pipe_in_ = fds[0];
	pipe_out_ = fds[1];
	ev_pipe_ = event_new(evbase_, pipe_in_, EV_READ | EV_PERSIST, pipehandler, this);
	event_add(ev_pipe_, NULL);
}


void GPXApplication::listen(void) {
//	int sfd = -1;
//
//	sigset_t mask;

	log_call();

//	// SIGHUP, SIGTERM, SIGINT, SIGQUIT management
//	sigemptyset(&mask);
//	sigaddset(&mask, SIGHUP);
//	sigaddset(&mask, SIGINT);
//	sigaddset(&mask, SIGPIPE);
//	sigaddset(&mask, SIGTERM);
//	sigaddset(&mask, SIGQUIT);
//	sigaddset(&mask, SIGCHLD);
//
//	if (pthread_sigmask(SIG_BLOCK, &mask, NULL) == -1) {
//		log_error("sigprocmask failure");
//		return;
//	}
//
//	sfd = signalfd(-1, &mask, SFD_NONBLOCK | SFD_CLOEXEC);
//
//	if (sfd == -1) {
//		log_error("signalfd failure");
//		return;
//	}
//
//	ev_signal_ = event_new(evbase_, sfd, EV_READ | EV_PERSIST, sighandler, this);
//	event_add(ev_signal_, NULL);

	if (ev_signal_ == NULL) {
		// SIGINT management
		ev_signal_ = evsignal_new(evbase_, SIGINT, sighandler, this);
		event_add(ev_signal_, NULL);
	}
}


void GPXApplication::loop(void) {
	log_call();

	event_base_loop(evbase_, 0);
}

void GPXApplication::loopexit(void) {
	log_call();

	event_base_loopexit(evbase_, NULL);
}

