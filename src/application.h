#ifndef __GPX2VIDEO__APPLICATION_H__
#define __GPX2VIDEO__APPLICATION_H__

#include <list>
#include <algorithm>
#include <cstdlib>
#include <cstdint>
#include <cstring>

#include <unistd.h>

#include "telemetrysettings.h"


class GPXApplication {
public:
	class Settings {
	public:
		Settings(std::string input_file="", 
			std::string output_file="",
			int max_duration_ms=0)
			: input_file_(input_file)
			, output_file_(output_file)
			, max_duration_ms_(max_duration_ms) {
		}

		const std::string& inputfile(void) const {
			return input_file_;
		}

		void setInputfile(const std::string &file) {
			input_file_ = file;
		}
		
		const std::string& outputfile(void) const {
			return output_file_;
		}

		void setOutputfile(const std::string &file) {
			output_file_ = file;
		}
		
		const unsigned int& maxDuration(void) const {
			return max_duration_ms_;
		}

		void dump(void) const {
			std::cout << "Application settings:" << std::endl;
			std::cout << "  input file: " << input_file_ << std::endl;	
			std::cout << "  output file: " << output_file_ << std::endl;	
		}

	protected:
		std::string input_file_;
		std::string output_file_;

		unsigned int max_duration_ms_;
	};

	class Task {
	public:
		enum Action {
			ActionStart,
			ActionPerform,
			ActionStop,
			ActionExit,
		};

		typedef void (*callback_t)(void *object);

		Task(GPXApplication &app, const std::string &name)
			: app_(app) 
			, name_(name) {
			is_running_ = false;
			is_suspended_ = false;
		}

		virtual ~Task() {
		}

		const std::string& name(void) {
			return name_;
		}

		const bool& is_running(void) const {
			return is_running_;
		}

		const bool& is_suspended(void) const {
			return is_suspended_;
		}

		virtual bool start(void);
		virtual bool run(void) = 0;
		virtual bool stop(void);

		void go(void);
		void abort(void);
		void schedule(void);
		void complete(void);
		void finish(void);
		void reset(void);

		void restore(void);
		void suspend(void);

	private:
		GPXApplication &app_;

		std::string name_;

		bool is_running_;
		bool is_suspended_;
	};

	enum Command {
		CommandNull,

		CommandSource,	// Dump map source list
		CommandFormat,  // Dump extract format supported
		CommandFilter, 	// Dump telemetry filter supported
		CommandMethod,  // Dump telemetry method supported
		CommandSmooth,  // Dump telemetry smooth supported
		CommandWidget,  // Dump widget supported
		CommandSync,	// Auto sync video time with gps sensor
		CommandExtract,	// Extract gps sensor data from video
		CommandClear,	// Clear cache directories
		CommandMap,		// Download & build map
		CommandTrack,	// Download, build map & draw track
		CommandConvert, // Convert telemetry data
		CommandCompute, // Compute telemetry data from gpx, csv...
		CommandImage,	// Render alpha image with telemetry overlay
		CommandVideo,	// Render video with telemetry overlay
		CommandTest, 	// Test tool

		CommandCount
	};

	GPXApplication(struct event_base *evbase);
	virtual ~GPXApplication();

	void setLogLevel(int level);
	void setLogQuiet(bool enable);

	bool progressInfo(void);
	void setProgressInfo(bool enable);

	static const std::string version(void);

	Settings& settings(void);
	void setSettings(const Settings &settings);

	Command& command(void) {
		return command_;
	}

	void setCommand(const Command &command) {
		command_ = command;
	}

	static std::string assets(const std::string &path = "");
	static std::string locale(void);

	void append(Task *task) {
		task->reset();

		tasks_.push_back(task);
	}

	void insert(Task *task, Task *before=NULL) {
		task->reset();

		if (before != NULL) {
			auto it = std::find(tasks_.begin(), tasks_.end(), before);

			if (it != tasks_.end())
				tasks_.insert(it, task);
		}
		else
			tasks_.push_front(task);
	}

	void remove(Task *task) {
		tasks_.remove(task);
	}

	void purge(void) {
		while (!tasks_.empty())
			tasks_.pop_front();
	}

	struct event_base *evbase(void) {
		return evbase_;
	}

	void perform(enum Task::Action action=Task::ActionPerform);
	void run(enum Task::Action action);
	void exec(void);
	void abort(void);

protected:
	static void sighandler(int sfd, short kind, void *data);
	static void pipehandler(int sfd, short kind, void *data);

	void init(void);
	void listen(void);

	void loop(void);
	void loopexit(void);

private:
	int pipe_in_;
	int pipe_out_;

	struct event *ev_pipe_;
	struct event *ev_signal_;
	struct event_base *evbase_;

	bool progress_info_;

	Command command_;
	Settings settings_;

	std::list<Task *> tasks_;
};


#endif

