#include <libintl.h>
#include <locale.h>
#include <pthread.h>

#include <iostream>
#include <exception>

#include <glibmm/binding.h>
#include <glibmm/datetime.h>
#include <glibmm/miscutils.h>
#include <glibmm/i18n.h>

//#include <giomm/simpleaction.h>
#include <giomm/settingsschemasource.h>

#include <gtkmm/window.h>
#include <gtkmm/application.h>
#include <gtkmm/applicationwindow.h>
#include <gtkmm/icontheme.h>
#include <gtkmm/filefilter.h>
#include <giomm/liststore.h>
#include <gtkmm/adjustment.h>
#include <gtkmm/headerbar.h>
#include <gtkmm/gestureclick.h>
#include <gtkmm/eventcontrollerkey.h>
#include <gtkmm/eventcontrollermotion.h>
#include <gtkmm/stackpage.h>
#include <gtkmm/frame.h>
#include <gtkmm/paned.h>
#include <gtkmm/box.h>
#include <gtkmm/listbox.h>
#include <gtkmm/entry.h>
#include <gtkmm/label.h>
#include <gtkmm/stackpage.h>

extern "C" {
#include <event2/event.h>
#include <libavcodec/avcodec.h>
}

#include "log_i.h"
#include "utils.h"
#include "compat.h"
#include "media.h"
#include "datetime.h"
#include "timesync.h"
#include "widgetstackpage.h"
#include "window.h"


GPX2VideoApplicationWindow::GPX2VideoApplicationWindow(BaseObjectType *cobject,
	const Glib::RefPtr<Gtk::Builder> &ref_builder) 
	: Gtk::ApplicationWindow(cobject)
	, GPXApplication(event_base_new())
	, ref_builder_(ref_builder)
	, media_file_("") 
	, layout_file_("") 
	, audio_device_(NULL)
	, loop_(true)
	, thread_(NULL)
	, media_(NULL)
	, renderer_(NULL) 
	, working_folder_(NULL)
	, working_layout_(NULL) {
	log_call();

	Gtk::Button *button;

	Glib::RefPtr<Gtk::StackPage> stackpage;

	// Set the window icon.
	Gtk::IconTheme::get_for_display(get_display())->add_resource_path("/com/progweb/gpx2video/icons");
//	set_default_icon_name("com.progweb.gpx2video");
	set_icon_name("com.progweb.gpx2video");
//	set_theme_name("gpx2video");

	// Get widgets from the Gtk::Builder file
	gears_ = ref_builder_->get_widget<Gtk::MenuButton>("gears");
	if (!gears_)
		throw std::runtime_error("No \"gears\" object in window.ui");

	play_button_ = ref_builder_->get_widget<Gtk::Button>("play_button");
	if (!play_button_)
		throw std::runtime_error("No \"play_button\" object in window.ui");

	progress_scale_ = ref_builder_->get_widget<Gtk::Scale>("progress_scale");
	if (!progress_scale_)
		throw std::runtime_error("No \"progress_scale\" object in window.ui");

	video_area_ = Gtk::Builder::get_widget_derived<GPX2VideoArea>(ref_builder_, "video_area", *this);
	if (!video_area_)
		throw std::runtime_error("No \"video_area\" object in window.ui");

	// Application settings
	bind_settings();

	// Load css
	load_css();

	// Media list
	media_model_ = GPX2VideoMediaListStore::create();

	// Connect the menu to the MenuButton gears_.
	// (The connection between action and menu item is specified in gears_menu.ui)
	Glib::RefPtr<Gtk::Builder> builder;

	builder = Gtk::Builder::create_from_resource("/com/progweb/gpx2video/ui/gears_menu.ui");
	auto menu = builder->get_object<Gio::MenuModel>("menu");
	if (!menu)
		throw std::runtime_error("No \"main_menu\" object in gears_menu.ui");

	gears_->set_menu_model(menu);

	// Append video stack page
	media_stackpage_ = GPX2VideoMediaStackPage::create();
	video_stackpage_ = GPX2VideoVideoStackPage::create();
	widget_stackpage_ = GPX2VideoWidgetStackPage::create(*this);
	settings_stackpage_ = GPX2VideoSettingsStackPage::create();
	telemetry_stackpage_ = GPX2VideoTelemetryStackPage::create();

	// Append video, widget & telemetry stackpage objects to stack
	info_stack_ = ref_builder_->get_widget<Gtk::Stack>("info_stack");
	if (!info_stack_)
		throw std::runtime_error("No \"info_stack\" object in window.ui");
	stackpage = info_stack_->add(*(video_stackpage_), video_stackpage_->name(), video_stackpage_->title());
	stackpage->set_icon_name(video_stackpage_->icon_name());
	stackpage = info_stack_->add(*(media_stackpage_), media_stackpage_->name(), media_stackpage_->title());
	stackpage->set_icon_name(media_stackpage_->icon_name());
	stackpage = info_stack_->add(*(telemetry_stackpage_), telemetry_stackpage_->name(), telemetry_stackpage_->title());
	stackpage->set_icon_name(telemetry_stackpage_->icon_name());
	stackpage = info_stack_->add(*(widget_stackpage_), widget_stackpage_->name(), widget_stackpage_->title());
	stackpage->set_icon_name(widget_stackpage_->icon_name());
	stackpage = info_stack_->add(*(settings_stackpage_), settings_stackpage_->name(), settings_stackpage_->title());
	stackpage->set_icon_name(settings_stackpage_->icon_name());

	// Video frame object
	builder = Gtk::Builder::create_from_resource("/com/progweb/gpx2video/ui/video_frame.ui");
	video_frame_ = Gtk::Builder::get_widget_derived<GPX2VideoVideoFrame>(builder, "video_frame");
	if (!video_frame_)
		throw std::runtime_error("No \"video_frame\" object in video_frame.ui");

	// Media frame object
	builder = Gtk::Builder::create_from_resource("/com/progweb/gpx2video/ui/media_frame.ui");
	media_frame_ = Gtk::Builder::get_widget_derived<GPX2VideoMediaFrame>(builder, "media_frame", media_model_);
	if (!media_frame_)
		throw std::runtime_error("No \"media_frame\" object in media_frame.ui");

	// Widget frame object
	builder = Gtk::Builder::create_from_resource("/com/progweb/gpx2video/ui/widget_frame.ui");
	widget_frame_ = Gtk::Builder::get_widget_derived<GPX2VideoWidgetFrame>(builder, "widget_frame", media_model_);
	if (!widget_frame_)
		throw std::runtime_error("No \"widget_frame\" object in widget_frame.ui");

	// Settings frame object
	builder = Gtk::Builder::create_from_resource("/com/progweb/gpx2video/ui/settings_frame.ui");
	settings_frame_ = Gtk::Builder::get_widget_derived<GPX2VideoSettingsFrame>(builder, "settings_frame");
	if (!settings_frame_)
		throw std::runtime_error("No \"settings_frame\" object in settings_frame.ui");

	// Telemetry frame object
	builder = Gtk::Builder::create_from_resource("/com/progweb/gpx2video/ui/telemetry_frame.ui");
	telemetry_frame_ = Gtk::Builder::get_widget_derived<GPX2VideoTelemetryFrame>(builder, "telemetry_frame");
	if (!telemetry_frame_)
		throw std::runtime_error("No \"telemetry_frame\" object in telemetry_frame.ui");

	// Append video, widget & telemetry frame objects to box
	auto box = ref_builder_->get_widget<Gtk::Box>("frames_box");
	if (!box)
		throw std::runtime_error("No \"frames_box\" object in window.ui");

	box->append(*media_frame_);
	box->append(*video_frame_);
	box->append(*widget_frame_);
	box->append(*settings_frame_);
	box->append(*telemetry_frame_);

	// By default
	video_frame_->set_visible(true);

	// Add actions and keyboard accelerators for the headerbar actions
	add_action("open", sigc::mem_fun(*this, &GPX2VideoApplicationWindow::on_action_open));
	add_action("save", sigc::mem_fun(*this, &GPX2VideoApplicationWindow::on_action_save));
	add_action("append", sigc::mem_fun(*this, &GPX2VideoApplicationWindow::on_action_append));

	use_creation_time_action_ = add_action("use_creation_time", sigc::mem_fun(*video_frame_, &GPX2VideoVideoFrame::on_action_use_creation_time));
   	use_gpmf_stream_action_ = add_action("use_gpmf_stream", sigc::mem_fun(*video_frame_, &GPX2VideoVideoFrame::on_action_use_gpmf_stream));
	use_gpx_data_action_ = add_action("use_gpx_data", sigc::mem_fun(*video_frame_, &GPX2VideoVideoFrame::on_action_use_gpx_data));

	// By default actions are disabled
	use_gpx_data_action_->set_enabled(false);
	use_gpmf_stream_action_->set_enabled(false);
	use_creation_time_action_->set_enabled(false);

	// Video, telemetry & widget frame listener
	video_frame_->signal_video_changed().connect(sigc::mem_fun(*this, &GPX2VideoApplicationWindow::on_video_changed));
	video_frame_->signal_timesync_requested().connect(sigc::mem_fun(*this, &GPX2VideoApplicationWindow::on_timesync_requested));
	widget_frame_->signal_widget_changed().connect(sigc::mem_fun(*this, &GPX2VideoApplicationWindow::on_widget_changed));
	settings_frame_->signal_widget_load_default_settings_requested().connect(sigc::mem_fun(*this, &GPX2VideoApplicationWindow::on_widget_load_default_settings_requested));
	telemetry_frame_->signal_telemetry_changed().connect(sigc::mem_fun(*this, &GPX2VideoApplicationWindow::on_telemetry_changed));

	// Connect signals
	play_button_->signal_clicked().connect(sigc::mem_fun(*this, &GPX2VideoApplicationWindow::on_play_clicked));

	auto adjustment = progress_scale_->get_adjustment();
	progress_scale_->signal_change_value().connect(sigc::bind(
				sigc::mem_fun(*this, &GPX2VideoApplicationWindow::on_progress_change_value), adjustment), false);
	video_area_->set_adjustment(adjustment);

	progress_scale_->set_format_value_func(
		[this] (double value) -> Glib::ustring {
			char buf[32];

			uint64_t ts = (uint64_t) value;

			int ms = ts % 1000;
			int sec = (ts / 1000) % 60;
			int min = (ts / 1000 / 60) % 60;
			int hour = (ts / 1000 / 60 / 60);

			// Media duration > 1 hour
			if (media_ && (media_->duration() > (1 * 60 * 60 * 1000)))
				sprintf(buf, "%02d:%02d:%02d", hour, min, sec);
			else
				sprintf(buf, "%02d:%02d.%03d", min, sec, ms);

			return Glib::ustring(buf);
		}
	);

	// Connect widgets button
	button = ref_builder_->get_widget<Gtk::Button>("widget_append_button");
	if (!button)
		throw std::runtime_error("No \"widget_append_button\" object in window.ui");

	button->signal_clicked().connect(sigc::mem_fun(*widget_stackpage_, &GPX2VideoWidgetStackPage::on_append_clicked));

	// Click listener
	auto gesture = Gtk::GestureClick::create();
	progress_scale_->add_controller(gesture);

	gesture->signal_pressed().connect(sigc::mem_fun(*this, &GPX2VideoApplicationWindow::on_progress_scale_pressed), false);
	gesture->signal_released().connect(sigc::mem_fun(*this, &GPX2VideoApplicationWindow::on_progress_scale_released), false);

	// Key listener
	auto keycontroller = Gtk::EventControllerKey::create();
	keycontroller->set_propagation_phase(Gtk::PropagationPhase::CAPTURE);
	video_area_->add_controller(keycontroller);

	keycontroller->signal_key_pressed().connect(sigc::mem_fun(*this, &GPX2VideoApplicationWindow::on_key_pressed), false);

	// Motion listener
	auto motioncontroller = Gtk::EventControllerMotion::create();
	video_area_->add_controller(motioncontroller);
	
	motioncontroller->signal_enter().connect(sigc::mem_fun(*this, &GPX2VideoApplicationWindow::on_video_area_mouse_enter), false);
	motioncontroller->signal_leave().connect(sigc::mem_fun(*this, &GPX2VideoApplicationWindow::on_video_area_mouse_leave), false);

//	// Gesture listener
//	auto gestureclick = Gtk::GestureClick::create();
//	video_area_->add_controller(gestureclick);
//
//	gestureclick->signal_pressed().connect(sigc::mem_fun(*this, &GPX2VideoApplicationWindow::on_video_area_mouse_pressed), false);
//	gestureclick->signal_released().connect(sigc::mem_fun(*this, &GPX2VideoApplicationWindow::on_video_area_mouse_released), false);

//	// Register application handle
//	video_area_->set_application(this);

	// Create audio device
	audio_device_ = GPX2VideoAudioDevice::create();
	video_area_->set_audio_device(audio_device_);

	// Create renderer context
	renderer_ = GPX2VideoRenderer::create(*this, renderer_settings_, telemetry_settings_);
	video_area_->set_renderer(renderer_);
	widget_frame_->set_renderer(renderer_);
	widget_stackpage_->set_renderer(renderer_);

	renderer_->signal_widget_appened().connect(sigc::mem_fun(*this, &GPX2VideoApplicationWindow::on_widget_appened));
	renderer_->signal_widget_position_changed().connect(sigc::mem_fun(*this, &GPX2VideoApplicationWindow::on_widget_position_changed));

	// GPX2Video application thread 
	start();

	// Connect video area
	video_area_->signal_widget_selected().connect(sigc::mem_fun(*this, &GPX2VideoApplicationWindow::on_widget_clicked));
	video_area_->signal_widget_position_changed().connect(sigc::mem_fun(*this, &GPX2VideoApplicationWindow::on_widget_position_changed));

	// Connect media category
	media_stackpage_->signal_media_changed().connect(sigc::mem_fun(*this, &GPX2VideoApplicationWindow::on_media_changed));

	// Connect widget list
	widget_stackpage_->signal_widget_selected().connect(sigc::mem_fun(*this, &GPX2VideoApplicationWindow::on_widget_selected));
	widget_stackpage_->signal_widget_remove_clicked().connect(sigc::mem_fun(*this, &GPX2VideoApplicationWindow::on_widget_remove_clicked));
	widget_stackpage_->signal_widget_visible_changed().connect(sigc::mem_fun(*this, &GPX2VideoApplicationWindow::on_widget_visible_changed));

	// Connect settings section
	settings_stackpage_->signal_section_changed().connect(sigc::mem_fun(*this, &GPX2VideoApplicationWindow::on_settings_section_changed));

	// Listen stack changes
	info_stack_->property_visible_child().signal_changed().connect(sigc::mem_fun(*this, &GPX2VideoApplicationWindow::on_stack_changed));
}


GPX2VideoApplicationWindow::~GPX2VideoApplicationWindow() {
	log_call();

	// Stop & destroy GPX2Video application thread
	stop();

	if (renderer_)
		delete renderer_;
	if (video_area_)
		delete video_area_;
}


GPX2VideoApplicationWindow * GPX2VideoApplicationWindow::create(void) {
	log_call();

	GPXApplication dummy(NULL);

	// Create a dummy instance before the call to Gtk::Builder::create_from_resource
	// This creation registers custom GPX2VideoWidget's class in the GType system.
	static_cast<void>(GPX2VideoArea(dummy));
	static_cast<void>(GPX2VideoMediaFrame());
	static_cast<void>(GPX2VideoVideoFrame());
	static_cast<void>(GPX2VideoWidgetFrame());
	static_cast<void>(GPX2VideoSettingsFrame());
	static_cast<void>(GPX2VideoTelemetryFrame());

	// Load the Builder file and instantiate its widgets.
	auto ref_builder = Gtk::Builder::create_from_resource("/com/progweb/gpx2video/ui/window.ui");

	auto window = Gtk::Builder::get_widget_derived<GPX2VideoApplicationWindow>(ref_builder, "application_window");

	if (!window)
		throw std::runtime_error("No \"application_window\" object in window.ui");

	return window;
}


/**
 * Exec GPX2Video core application in thread (evbase)
 */
void GPX2VideoApplicationWindow::run(void) {
	log_call();

	std::string name = "gpx2video-core";

	pthread_setname_np(pthread_self(), name.c_str());

	while (loop_)
		loop();
}


/**
 * Start GPX2Video core thread
 */
void GPX2VideoApplicationWindow::start(void) {
	log_call();

	loop_ = true;

	if (!thread_) {
		thread_ = new std::thread([this] {
			run();
		});
	}
}


/**
 * Stop GPX2Video core thread
 */
void GPX2VideoApplicationWindow::stop(void) {
	log_call();

	loop_ = false;

	if (thread_) {
		perform(Task::ActionExit);

		if (thread_->joinable())
			thread_->join();

		delete thread_;
	}
}


/**
 *
 */
void GPX2VideoApplicationWindow::bind_settings(void) {
	const std::string id = "com.progweb.gpx2video";

	const Glib::RefPtr<Gio::SettingsSchemaSource> source = Gio::SettingsSchemaSource::get_default();

	if (!source) {
		log_error("Gets the default system schema source failure!");
		return;
	}

	if (source->lookup(id, true) == NULL) {
		log_warn("Schema '%s' not installed!", id.c_str());
		return;
	}

	// Open & load user settings
	settings_ = Gio::Settings::create(id);

	if (settings_) {
		settings_->bind("width",
				this, 
				"default-width", 
				Gio::Settings::BindFlags::DEFAULT
		);

		settings_->bind("height",
				this, 
				"default-height", 
				Gio::Settings::BindFlags::DEFAULT
		);

		settings_->bind("is-maximized",
				this, 
				"maximized", 
				Gio::Settings::BindFlags::DEFAULT
		);

		settings_->bind("is-fullscreen",
				this, 
				"fullscreened", 
				Gio::Settings::BindFlags::DEFAULT
		);
	}
}


void GPX2VideoApplicationWindow::load_css(void) {
	log_call();

	// load css
	auto css_provider = Gtk::CssProvider::create();
	css_provider->load_from_data(
		"gridview.icon-grid {"
		"  background-color: #1d1d1d;"
		"}"
	);

	// Apply CSS to the whole application
	Gtk::StyleContext::add_provider_for_display(
		Gdk::Display::get_default(),
		css_provider,
		GTK_STYLE_PROVIDER_PRIORITY_APPLICATION
	);
}


/**
 * Open icon file (svg)
 *
 * Append icon file to user icons list
 *
 * Called from GTK main thread
 */
void GPX2VideoApplicationWindow::open_icon_file(const Glib::RefPtr<const Gio::File> &file) {
	log_call();

	Glib::ustring filename = file->get_parse_name();

	if (filename.empty())
		return;

	log_info("Append icon file: %s", filename.c_str());

	media_model_->append(
		GPX2VideoMedia::MediaIcon,
		filename
	);
}


/**
 * Open image file (png / jpg)
 *
 * Append image file to user images list
 *
 * Called from GTK main thread
 */
void GPX2VideoApplicationWindow::open_image_file(const Glib::RefPtr<const Gio::File> &file) {
	log_call();

	Glib::ustring filename = file->get_parse_name();

	if (filename.empty())
		return;

	log_info("Append image file: %s", filename.c_str());

	media_model_->append(
		GPX2VideoMedia::MediaImage,
		filename
	);
}


/**
 * Open XML layout file
 *
 *  - load each widgets
 *  - append each widgets to UI list
 *  - notify video area to refresh view
 *
 * Called from GTK main thread
 * Can be called from the application startup as user open a project file.
 * Can be called at runtime from the application menu.
 */
void GPX2VideoApplicationWindow::open_layout_file(const Glib::RefPtr<const Gio::File> &file) {
	log_call();
	
	Glib::ustring layout_file = file->get_parse_name();

	if (layout_file.empty())
		return;

	// Save name
	layout_file_ = layout_file;

	// Check if video media file is already opened
	if (media_ == NULL)
		return;

	// Unselect widget
	widget_frame_->set_widget_selected(NULL);

	// Clear widgets list
	widget_stackpage_->purge();

	// Video renderer
	renderer_->setLayoutFile(layout_file_);

//	// Exec async widgets tasks
//	perform(Task::ActionStart);

	// Populate widgets & media list
	for (GPX2VideoWidget *item : renderer_->widgets()) {
		widget_stackpage_->append(item);

		if (item->widget()->theme().icon() == VideoWidget::Theme::IconUserFile) {
			media_model_->append(
				GPX2VideoMedia::MediaIcon,
				item->widget()->theme().iconFile().c_str()
			);
		}

		if (item->widget()->type() == VideoWidget::WidgetImage) {
			media_model_->append(
				GPX2VideoMedia::MediaImage,
				item->widget()->source().c_str()
			);
		}
	}

	// Refresh video preview
	video_area_->update_layout();
}


/**
 * Open media file
 *
 *  - detect video properties
 *  - update video ui section
 *  - notify video area to refresh view
 *
 * Called from GTK main thread
 * Can be called from the application startup as user open a project file.
 * Can be called at runtime from the application menu.
 */
void GPX2VideoApplicationWindow::open_media_file(const Glib::RefPtr<const Gio::File> &file) {
	log_call();

	VideoStreamPtr stream;
	Glib::DateTime creationtime;

	media_file_ = file->get_parse_name();

	// Probe input media
	media_ = Decoder::probe(media_file_);

	// Video renderer
	renderer_->setMediaContainer(media_);

	// Video resolution
	stream = media_->getVideoStream();

	// Video creation time
//#if GLIBMM_CHECK_VERSION(2, 80, 0)
//	creationtime = Glib::DateTime::create_from_utc_usec(media_->creationTime() * 1000);
//#else
//	creationtime = Glib::DateTime::create_from_iso8601(Datetime::timestamp2iso(media_->creationTime()));
//#endif
	creationtime = Glib::DateTime::create_now_local(media_->creationTime() / 1000);

	// Populate video properties
	video_stackpage_->set_media(media_);

	// Update actions
	use_creation_time_action_->set_enabled(media_->creationTime() != 0);
	use_gpmf_stream_action_->set_enabled(media_->hasDataStream("GoPro MET"));

	// Update video frame
	video_frame_->set_video_selected(media_);

	// Update video area widget
	video_area_->open_stream(media_);

	// At last, load layout file if already opened
	open_layout_file(Gio::File::create_for_path(layout_file_));

	// Update headerbar with media name
	update_headerbar();
}


/**
 * Open telemetry file
 *
 *  - load telemetry data
 *  - apply telemetry compute settings
 *  - notify renderer to update widgets
 *
 * Called from GTK main thread
 * Can be called from the application startup as user open a project file.
 * Can be called at runtime from the application menu.
 */
void GPX2VideoApplicationWindow::open_telemetry_file(const Glib::RefPtr<const Gio::File> &file) {
	log_call();

	auto filename = file->get_parse_name();

	// Register telemetry file
	settings().setInputfile(filename);

	// Update telemetry settings
	// TODO load user preferences...
	telemetry_settings_.setTelemetryMethod(TelemetrySettings::MethodInterpolate, 250);
//	telemetry_settings_.setTelemetryMethod(TelemetrySettings::MethodInterpolate, 1000);
//	telemetry_settings_.setTelemetryMethod(TelemetrySettings::MethodInterpolate, 2000);

	// Load telemetry data
	TelemetrySource *source = TelemetryMedia::open(filename, telemetry_settings_, true);

	// Update actions
	use_gpx_data_action_->set_enabled(true);

	// Update ui components
	video_frame_->set_telemetry(source);
	telemetry_frame_->set_telemetry(source);
	telemetry_stackpage_->set_telemetry(source);

	// Use telemetry data for rendering
	renderer_->set_telemetry(source);
}


/**
 *
 */
void GPX2VideoApplicationWindow::update_stack(void) {
	log_call();

//	  auto tab = dynamic_cast<Gtk::ScrolledWindow*>(m_stack->get_visible_child());
//  if (!tab)
//    return;
//
//  auto view = dynamic_cast<Gtk::TextView*>(tab->get_child());
//  if (!view)
//  {
//    std::cout << "ExampleAppWindow::update_words(): No visible text view." << std::endl;
//    return;
//  }
}


/**
 *
 */
void GPX2VideoApplicationWindow::update_headerbar(void) {
	log_call();

	Gtk::Box *vbox = NULL;

	auto headerbar = ref_builder_->get_widget<Gtk::HeaderBar>("header_headerbar");
	if (!headerbar)
		throw std::runtime_error("No \"header_headerbar\" object in window.ui");

	if (media_ != NULL) {
		size_t pos;

		std::string home = Glib::get_home_dir();
		std::string name = Glib::path_get_basename(Glib::StdStringView(media_file_));
		std::string path = Glib::path_get_dirname(Glib::StdStringView(media_file_));

		if ((pos = path.find(home)) != std::string::npos) {
			path.replace(pos, home.length(), "~");
		}

		// 
		auto title_label = Gtk::make_managed<Gtk::Label>();
		title_label->set_markup("<b>" + name + "</b>");
		title_label->set_halign(Gtk::Align::CENTER);

		auto subtitle_label = Gtk::make_managed<Gtk::Label>();
		subtitle_label->set_markup(path);
		subtitle_label->set_halign(Gtk::Align::CENTER);
		subtitle_label->add_css_class("dim-label");

		vbox = Gtk::make_managed<Gtk::Box>(Gtk::Orientation::VERTICAL, 0);
		vbox->set_valign(Gtk::Align::CENTER);
		vbox->append(*title_label);
		vbox->append(*subtitle_label);
	}

	headerbar->set_title_widget(*vbox);
}


/**
 *
 */
void GPX2VideoApplicationWindow::toggle_pause(void) {
	log_call();

	video_area_->toggle_pause();

	if (video_area_->is_playing())
		play_button_->set_icon_name("media-playback-pause-symbolic");
	else
		play_button_->set_icon_name("media-playback-start-symbolic");
}


/**
 *
 */
void GPX2VideoApplicationWindow::toggle_fullscreen(void) {
	log_call();

	auto paned = ref_builder_->get_widget<Gtk::Paned>("info_paned");
	if (!paned)
		throw std::runtime_error("No \"info_paned\" object in window.ui");

	if (is_fullscreen()) {
		paned->set_visible(true);
		unfullscreen();
	}
	else {
		paned->set_visible(false);
		fullscreen();
	}
}


/**
 * Save XML layout file
 *
 *  - serialize layout description
 *
 * Called from GTK main thread
 */
void GPX2VideoApplicationWindow::save_layout_file(const Glib::RefPtr<const Gio::File> &file) {
	log_call();

	auto filename = file->get_parse_name();

	// Open output stream
	std::ofstream out = std::ofstream(filename);

	if (!out.is_open()) {
		log_error("Open '%s' failure", filename.c_str());
		return;
	}

	out << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>" << std::endl;
	out << "<layout>" << std::endl;

	for (GPX2VideoWidget *item : renderer_->widgets()) {
		Utils::IndentingOStreambuf indent(out, 4);

		item->widget()->save(out);
	}

	out << "</layout>" << std::endl;

	log_notice("Layout exported in '%s' with success", filename.c_str());
}


/**
 * Open media or layout file
 *
 * Called from GTK main thread
 */
void GPX2VideoApplicationWindow::on_action_open(void) {
	log_call();

	// File filter
	Glib::RefPtr<Gtk::FileFilter> default_filter;

	auto filter_video = Gtk::FileFilter::create();
	filter_video->set_name(_("All video files"));
	filter_video->add_mime_type("video/*");

	auto filter_layout = Gtk::FileFilter::create();
	filter_layout->set_name(_("All layout files"));
//	filter_layout->add_mime_type("application/xml");
	filter_layout->add_suffix("xml");

	// Default filter
	if (media_ == NULL)
		default_filter = filter_video;
	else
		default_filter = filter_layout;

	// Create file chooser dialog
#if GTKMM_CHECK_VERSION(4, 10, 0)
	auto dialog = Gtk::FileDialog::create(); 

	dialog->set_title(_("Open a file"));
	dialog->set_modal(true);
	dialog->set_initial_folder(working_folder_);

	// Add filters, so that only certain file types can be selected:
	auto filters = Gio::ListStore<Gtk::FileFilter>::create();

	filters->append(filter_video);
	filters->append(filter_layout);

	dialog->set_filters(filters);
	dialog->set_default_filter(default_filter);

	// Bind open file signal
	dialog->open(*this, sigc::bind(
				sigc::mem_fun(*this, &GPX2VideoApplicationWindow::on_file_dialog_open_clicked), dialog));
#else
	auto dialog = new Gtk::FileChooserDialog(*this, _("Open a file"), Gtk::FileChooserDialog::Action::OPEN);

	dialog->set_transient_for(*this);
	dialog->set_modal(true);
	dialog->set_current_folder(working_folder_);
	dialog->set_default_size(640, 480);
	dialog->add_filter(filter_video);
	dialog->add_filter(filter_layout);
	dialog->set_filter(default_filter);
	dialog->add_button(_("Ok"), Gtk::ResponseType::OK);
	dialog->show();

	dialog->signal_response().connect(sigc::bind(
				sigc::mem_fun(*this, &GPX2VideoApplicationWindow::on_file_dialog_open_clicked), dialog));
#endif
}


/**
 * Save layout file
 *
 * Called from GTK main thread
 */
void GPX2VideoApplicationWindow::on_action_save(void) {
	log_call();

	// File filter
	auto filter = Gtk::FileFilter::create();
	filter->set_name(_("All layout files"));
//	filter->add_mime_type("application/xml");
	filter->add_suffix("xml");

	// Create file chooser dialog
#if GTKMM_CHECK_VERSION(4, 10, 0)
	auto dialog = Gtk::FileDialog::create(); 

	std::string name = Glib::path_get_basename(Glib::StdStringView(layout_file_));

	dialog->set_title(_("Export layout"));
	dialog->set_modal(true);
	dialog->set_initial_folder(working_layout_);
	dialog->set_initial_name(name.empty() ? "layout.xml" : name);

	// Add filters, so that only certain file types can be selected:
	auto filters = Gio::ListStore<Gtk::FileFilter>::create();

	filters->append(filter);

	dialog->set_default_filter(filter);
	dialog->set_filters(filters);

	// Bind open file signal
	dialog->save(*this, sigc::bind(
				sigc::mem_fun(*this, &GPX2VideoApplicationWindow::on_file_dialog_save_clicked), dialog));
#else
	auto dialog = new Gtk::FileChooserDialog(*this, _("Export layout"), Gtk::FileChooserDialog::Action::SAVE);

	dialog->set_transient_for(*this);
	dialog->set_modal(true);
	dialog->set_file(working_layout_);
	dialog->set_default_size(640, 480);
	dialog->add_filter(filter);
	dialog->set_filter(filter);
	dialog->add_button(_("Ok"), Gtk::ResponseType::OK);
	dialog->show();

	dialog->signal_response().connect(sigc::bind(
				sigc::mem_fun(*this, &GPX2VideoApplicationWindow::on_file_dialog_save_clicked), dialog));
#endif
}


/**
 * Load telemetry file
 *
 * Later shoule be able to load several telemetry files
 * (ak. gpx file, gmpf stream and more)
 *
 * Called from GTK main thread
 */
void GPX2VideoApplicationWindow::on_action_append(void) {
	log_call();

	// File filter
	Glib::RefPtr<Gtk::FileFilter> default_filter;

	auto filter_gpx = Gtk::FileFilter::create();
	filter_gpx->set_name(_("All GPX/TCX files"));
	filter_gpx->add_mime_type("application/gpx+xml");
	filter_gpx->add_mime_type("application/vnd.garmin.tcx+xml");
	filter_gpx->add_suffix("tcx");

	auto filter_csv = Gtk::FileFilter::create();
	filter_csv->set_name(_("All CSV files"));
	filter_csv->add_mime_type("text/csv");

	auto filter_icon = Gtk::FileFilter::create();
	filter_icon->set_name(_("All icon files"));
	filter_icon->add_mime_type("image/svg+xml");

	auto filter_image = Gtk::FileFilter::create();
	filter_image->set_name(_("All image files"));
	filter_image->add_mime_type("image/png");
	filter_image->add_mime_type("image/jpeg");

	// Default filter
	if (settings().inputfile() == "")
		default_filter = filter_gpx;
	else
		default_filter = filter_image;

	// Create file chooser dialog
#if GTKMM_CHECK_VERSION(4, 10, 0)
	auto dialog = Gtk::FileDialog::create(); 

	dialog->set_title(_("Open an image or a telemetry file"));
	dialog->set_modal(true);
	dialog->set_initial_folder(working_folder_);

	// Add filters, so that only certain file types can be selected:
	auto filters = Gio::ListStore<Gtk::FileFilter>::create();

	filters->append(filter_gpx);
	filters->append(filter_csv);
	filters->append(filter_icon);
	filters->append(filter_image);

	dialog->set_filters(filters);
	dialog->set_default_filter(default_filter);

	// Bind open file signal
	dialog->open(*this, sigc::bind(
				sigc::mem_fun(*this, &GPX2VideoApplicationWindow::on_file_dialog_open_clicked), dialog));
#else
	auto dialog = new Gtk::FileChooserDialog(*this, _("Open an image or a telemetry file"), Gtk::FileChooserDialog::Action::OPEN);

	dialog->set_transient_for(*this);
	dialog->set_modal(true);
	dialog->set_current_folder(working_folder_);
	dialog->set_default_size(640, 480);
	dialog->add_filter(filter_gpx);
	dialog->add_filter(filter_csv);
	dialog->add_filter(filter_icon);
	dialog->add_filter(filter_image);
	dialog->add_button(_("Ok"), Gtk::ResponseType::OK);
	dialog->show();

	dialog->signal_response().connect(sigc::bind(
				sigc::mem_fun(*this, &GPX2VideoApplicationWindow::on_file_dialog_open_clicked), dialog));
#endif
}


/**
 * Notification timesync changed
 *
 * Start time synchronization from GPMS stream changed.
 *
 * Called from GTK main thread
 */
void GPX2VideoApplicationWindow::on_timesync_changed(void) {
	log_call();

	// Update ui
	video_frame_->refresh();

	// Timestamp updated
	renderer_->update_telemetry_settings();
	renderer_->reset_timestamp();

	// Restore rendering
	renderer_->restore();

	// Video refresh
	video_area_->refresh();
}


/**
 * Notification timesync requested
 *
 * User whish set video start time from GPMF stream.
 * So exec timesync task is required.
 *
 * Called from GTK main thread
 */
void GPX2VideoApplicationWindow::on_timesync_requested(void) {
	log_call();

	GPX2VideoTimeSync *timesync = NULL;

	log_info("Start video timesync task");

	// Suspend rendering
	renderer_->suspend();

	// Create timesync task
	timesync = GPX2VideoTimeSync::create(*this, media_);

	// Listen event
	timesync->signal_timesync_changed().connect(sigc::mem_fun(*this, &GPX2VideoApplicationWindow::on_timesync_changed));

	// Exec task
	timesync->exec();
}


/**
 * Notification video change
 *
 * User has changed video properties as start time.
 * So refresh video area is required.
 *
 * Called from GTK main thread
 */
void GPX2VideoApplicationWindow::on_video_changed(void) {
	log_call();

	log_info("Video metadata changed");

	// Compute telmetry range
	renderer_->computeTelemetryRange();

	// Timestamp updated
	renderer_->reset_timestamp();

	// Video refresh
	video_area_->refresh();
}


/**
 * Notification widget change
 *
 * User has changed widget properties (size, position...)
 * So refresh video area is required.
 *
 * Called from GTK main thread
 */
void GPX2VideoApplicationWindow::on_widget_changed(void) {
	log_call();

	log_info("Widget properties changed");

	video_area_->refresh();
}


void GPX2VideoApplicationWindow::on_widget_appened(GPX2VideoWidget *widget) {
	log_call();

	widget_stackpage_->append(widget);
}

/**
 * Notification widgets position computed
 *
 * Update the UI
 *
 * Called from GTK main thread
 */
void GPX2VideoApplicationWindow::on_widget_position_changed(GPX2VideoWidget *widget) {
	log_call();

	(void) widget;

	widget_frame_->update();
}


void GPX2VideoApplicationWindow::on_widget_load_default_settings_requested(void) {
	log_call();

	// Apply default settings for each widget
	renderer_->apply_default_settings();
}


/**
 * Notification telemetry settings change
 *
 * User has changed telemetry settings (filter, pause detection, prediction...)
 * So refresh widgets is required.
 *
 * Called from GTK main thread
 */
void GPX2VideoApplicationWindow::on_telemetry_changed(void) {
	log_call();

	log_info("Telemetry settings changed");

	renderer_->update_telemetry_settings();
	renderer_->refresh();
}


/**
 * Notification play/stop
 *
 * User starts or stops the video rendering.
 *
 * Called from GTK main thread
 */
void GPX2VideoApplicationWindow::on_play_clicked(void) {
	log_call();

	this->toggle_pause();
}


/**
 * Notification video progress change
 *
 * User seeks. So update the video stream position then refresh view.
 *
 * Called from GTK main thread
 */
bool GPX2VideoApplicationWindow::on_progress_change_value(Gtk::ScrollType type, double value, 
		const Glib::RefPtr<Gtk::Adjustment> &adjustment) {
	log_call();

	double diff = (value - adjustment->get_value()) / 1000.0;

	(void) type;
//	(void) value;

//	log_notice("PROGESS CHANGE VALUE %f => %f", adjustment->get_value(), value);

	video_area_->seek(diff);

	return false;
}


/**
 * Notification video progress pressed
 *
 * User starts to change the video position.
 *
 * Called from GTK main thread
 */
void GPX2VideoApplicationWindow::on_progress_scale_pressed(guint n, double x, double y) {
	log_call();

	(void) n;
	(void) x;
	(void) y;

//	log_info("PROGRES SCALE PRESSED");

	video_area_->seeking(true);
}


/**
 * Notification video progress released
 *
 * User stops to change the video position.
 *
 * Called from GTK main thread
 */
void GPX2VideoApplicationWindow::on_progress_scale_released(guint n, double x, double y) {
	log_call();

	(void) n;
	(void) x;
	(void) y;

//	log_info("PROGRES SCALE RELEASED");

	video_area_->seeking(false);
}


/**
 * Notification key pressed
 *
 * Move in video stream.
 *
 * Called from GTK main thread
 */
bool GPX2VideoApplicationWindow::on_key_pressed(guint keyvalue, guint rawvalue, Gdk::ModifierType modifier) {
	log_call();

	(void) rawvalue;
	(void) modifier;

	switch (keyvalue) {
	case GDK_KEY_f:
		log_notice("Toggle fullscreen / unfullscreen (key 'f')");
		toggle_fullscreen();
		break;

	case GDK_KEY_s:
		log_notice("Move to next frame (key 's')");
		video_area_->step_to_next_frame();
		break;

	case GDK_KEY_space:
		log_notice("Toggle play / pause (key 'space')");
		this->toggle_pause();
		break;

	case GDK_KEY_Left:
		log_notice("Seek -10.0s");
		video_area_->seek(-10.0);
		break;

	case GDK_KEY_Right:
		log_notice("Seek +10.0s");
		video_area_->seek(10.0);
		break;

	case GDK_KEY_Down:
		log_notice("Seek -60.0s");
		video_area_->seek(-60.0);
		break;

	case GDK_KEY_Up:
		log_notice("Seek +60.0s");
		video_area_->seek(60.0);
		break;

	default:
//		log_notice("KEY PRESSED %x", keyvalue);
		return false;
	}

	return true;
}


void GPX2VideoApplicationWindow::on_video_area_mouse_enter(double x, double y) {
	log_call();

	(void) x;
	(void) y;

	video_area_->set_focusable(true);
	video_area_->grab_focus();
}


void GPX2VideoApplicationWindow::on_video_area_mouse_leave(void) {
	log_call();

	unset_focus();
}


/**
 * Notification video, telemetry or widgets stack change
 *
 * Update the UI from the selected stack
 *
 * Called from GTK main thread
 */
void GPX2VideoApplicationWindow::on_stack_changed(void) {
	log_call();

	// Video / Telemetry / Widget editing
	Glib::ustring name = info_stack_->get_visible_child_name();

	log_info("Stack changed: %s", name.c_str());

	// Widget append button
	auto button = ref_builder_->get_widget<Gtk::Button>("widget_append_button");
	if (!button)
		throw std::runtime_error("No \"widget_append_button\" object in window.ui");

	button->set_visible((name == "widget_page"));

	// Update visible frame
	video_frame_->set_visible((name == "video_page"));
	media_frame_->set_visible((name == "media_page"));
	widget_frame_->set_visible((name == "widget_page"));
	settings_frame_->set_visible((name == "settings_page"));
	telemetry_frame_->set_visible((name == "telemetry_page"));
}


void GPX2VideoApplicationWindow::on_media_changed(void) {
	log_call();

	// List media by category
	media_frame_->set_media(media_stackpage_->get_media());
}


void GPX2VideoApplicationWindow::on_widget_clicked(GPX2VideoWidget *widget) {
	log_call();

	if (widget != NULL) {
		// Make widget stackpage visible
		info_stack_->set_visible_child(*widget_stackpage_);
	}

	// Select / unselect the widget
	widget_stackpage_->set_widget_selected(widget);
}


/**
 * Notification widget selected
 *
 * Update the UI from the selected widget
 *
 * Called from GTK main thread by GPX2VideoWidgetStackPage
 */
void GPX2VideoApplicationWindow::on_widget_selected(GPX2VideoWidget *widget) {
	log_call();

	if (widget)
		log_notice("Widget '%s' selected", widget->name().c_str());
	else
		log_notice("None selected widget");

	widget_frame_->set_widget_selected(widget);
}


/**
 * Notification widget removed
 *
 * Destroy & update the UI
 *
 * Called from GTK main thread by GPX2VideoWidgetStackPage
 */
void GPX2VideoApplicationWindow::on_widget_remove_clicked(GPX2VideoWidget *widget) {
	log_call();

	log_notice("Widget '%s' removed", widget->name().c_str());

	// Unselect widget
	if (widget_frame_->widget_selected() == widget)
		widget_frame_->set_widget_selected(NULL);

	// Remove widget from the widgets list
	widget_stackpage_->remove(widget);

	// At last, remove & destroy widget
	renderer_->remove(widget);
}


/**
 * Notification widget visible changed
 *
 * Update the widget visibility
 *
 * Called from GTK main thread by GPX2VideoWidgetStackPage
 */
void GPX2VideoApplicationWindow::on_widget_visible_changed(GPX2VideoWidget *widget) {
	log_call();

	bool visible = widget->widget()->visible();

	log_notice("Widget '%s' visible: %s", widget->name().c_str(), 
			visible ? "true" : "false");

	// Compute new position
	renderer_->compute();

	// Refresh
	renderer_->refresh(widget);
}


void GPX2VideoApplicationWindow::on_settings_section_changed(void) {
	log_call();

	// Show settings section
	settings_frame_->set_section(settings_stackpage_->get_section());
}


/**
 * File dialog selection
 *
 * Called from GTK main thread
 */
#if GTKMM_CHECK_VERSION(4, 10, 0)
void GPX2VideoApplicationWindow::on_file_dialog_open_clicked(const Glib::RefPtr<Gio::AsyncResult> &result,
		const Glib::RefPtr<Gtk::FileDialog> &dialog) {
	log_call();

	// Get selected file
	auto file = dialog->open_finish(result);

	if (!file)
		return;

	// Save working folder
	working_folder_ = file->get_parent();

	// Get filename
	auto info = file->query_info();
	auto type = info->get_content_type();
	auto ext = get_file_extension(file).lowercase();

	log_notice("Open %s file with '%s' mimetype (ext: '%s')", file->get_parse_name().c_str(), std::string(type).c_str(), ext.c_str());

	// Open layout or media file
	if ((type == "application/gpx+xml") || (type == "text/csv")) 
		open_telemetry_file(file);
	else if ((ext == "tcx") || (type == "application/vnd.garmin.tcx+xml"))
		open_telemetry_file(file);
	else if (type == "application/xml") {
		open_layout_file(file);

		working_layout_ = file;
	}
	else if (type == "image/svg+xml")
		open_icon_file(file);
	else if ((type == "image/png") || (type == "image/jpeg")) 
		open_image_file(file);
	else
		open_media_file(file);
}
#else
void GPX2VideoApplicationWindow::on_file_dialog_open_clicked(
		int response_id, Gtk::FileChooserDialog *dialog) {
	log_call();

	Glib::RefPtr<const Gio::File> file = NULL;

	// Save working folder
	working_folder_ = dialog->get_current_folder();

	// Get selected file
	switch (response_id) {
	case Gtk::ResponseType::OK:
		file = dialog->get_file();
		break;

	default:
		break;
	}

	// Close & destroy file chooser dialog
	delete dialog;

	if (!file)
		return;

	// Save working folder
	working_folder_ = file->get_parent();

	// Open layout or media file
	auto info = file->query_info();
	auto type = info->get_content_type();
	auto ext = get_file_extension(file).lowercase();

	log_notice("Open %s file with '%s' mimetype (ext: '%s')", file->get_parse_name().c_str(), std::string(type).c_str(), ext.c_str());

	if ((type == "application/gpx+xml") || (type == "text/csv")) 
		open_telemetry_file(file);
	else if ((ext == "tcx") || (type == "application/vnd.garmin.tcx+xml"))
		open_telemetry_file(file);
	else if (type == "application/xml") {
		open_layout_file(file);

		working_layout_ = file;
	}
	else if (type == "image/svg+xml")
		open_icon_file(file);
	else if ((type == "image/png") || (type == "image/jpeg")) 
		open_image_file(file);
	else
		open_media_file(file);
}
#endif

/**
 * File dialog selection
 *
 * Called from GTK main thread
 */
#if GTKMM_CHECK_VERSION(4, 10, 0)
void GPX2VideoApplicationWindow::on_file_dialog_save_clicked(const Glib::RefPtr<Gio::AsyncResult> &result,
		const Glib::RefPtr<Gtk::FileDialog> &dialog) {
	log_call();

	auto file = dialog->save_finish(result);

	if (!file)
		return;

	// Export layout
	log_notice("Export layout in %s ", file->get_parse_name().c_str());

	save_layout_file(file);
}
#else
void GPX2VideoApplicationWindow::on_file_dialog_save_clicked(
		int response_id, Gtk::FileChooserDialog *dialog) {
	log_call();

	Glib::RefPtr<const Gio::File> file = NULL;

	switch (response_id) {
	case Gtk::ResponseType::OK:
		file = dialog->get_file();
		break;

	default:
		break;
	}

	// Close & destroy file chooser dialog
	delete dialog;

	if (!file)
		return;

	// Export layout
	log_notice("Export layout in %s ", file->get_parse_name().c_str());

	save_layout_file(file);
}
#endif


Glib::ustring GPX2VideoApplicationWindow::get_file_extension(const Glib::RefPtr<const Gio::File> &file) {
	log_call();

	if (!file)
		return "";

	std::string basename = file->get_basename();

	std::size_t pos = basename.rfind('.');

	if ((pos == std::string::npos) || (pos == 0) || (pos == basename.length() - 1))
		return "";

	return basename.substr(pos + 1);
}

