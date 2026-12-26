/*
DragonStems - records single sources of OBS Studio into separate files
Copyright (C) 2026 RedDragonNode

This program is free software; you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation; either version 2 of the License, or
(at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License along
with this program. If not, see <https://www.gnu.org/licenses/>
*/

#include <obs-module.h>
#include <obs-frontend-api.h>
#include <callback/calldata.h>
#include <callback/proc.h>
#include <plugin-support.h>
#include <util/platform.h>

#include "controller.hpp"
#include "settings-dialog.hpp"
#include "settings.hpp"
#include "stems-dock.hpp"

#include <QAction>
#ifdef DRAGONSTEMS_UI_GRAB
#include <QTabWidget>
#include <QTimer>
#endif
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QMainWindow>
#include <QScreen>
#include <QMetaObject>
#include <QPointer>
#include <QHash>

#include <mutex>
#include <vector>

OBS_DECLARE_MODULE()
OBS_MODULE_USE_DEFAULT_LOCALE(PLUGIN_NAME, "en-US")
OBS_MODULE_AUTHOR("RedDragonNode")

namespace {

/* Interface for other plugins and scripts, see docs/integration.md */
constexpr long long ApiVersion = 1;
constexpr const char *DockId = "dragonstems-status";

QPointer<SettingsDialog> dialog;
QPointer<StemsDock> dock;
obs_hotkey_pair_id hotkeys = OBS_INVALID_HOTKEY_PAIR_ID;

QWidget *MainWindow()
{
	return static_cast<QWidget *>(obs_frontend_get_main_window());
}

void OpenSettings()
{
	if (!dialog)
		dialog = new SettingsDialog(MainWindow());
	else
		dialog->Reload();
	dialog->show();
	/* 50 px from every edge of the screen OBS is on, frame included */
	QScreen *screen = MainWindow() ? MainWindow()->screen() : QGuiApplication::primaryScreen();
	if (screen) {
		const QRect area = screen->availableGeometry().adjusted(50, 50, -50, -50);
		const QRect frame = dialog->frameGeometry(), inner = dialog->geometry();
		const QMargins border(inner.left() - frame.left(), inner.top() - frame.top(),
				      frame.right() - inner.right(), frame.bottom() - inner.bottom());
		dialog->setGeometry(area.marginsRemoved(border));
	}
	dialog->raise();
	dialog->activateWindow();
}

/* Runs fn on the Qt main thread (procs and hotkeys may come from others) */
template<typename F> void OnMainThread(F fn)
{
	QMetaObject::invokeMethod(Controller::Instance(), fn, Qt::QueuedConnection);
}

void ProcGetApi(void *, calldata_t *cd)
{
	calldata_set_int(cd, "version", ApiVersion);
}

void ProcStart(void *, calldata_t *)
{
	OnMainThread([] { Controller::Instance()->StartManual(); });
}

void ProcStop(void *, calldata_t *)
{
	OnMainThread([] { Controller::Instance()->StopManual(); });
}

/* What dragonstems_get_state reports. Procs may be called from any thread,
 * while runs are created and deleted on the Qt main thread, so the main
 * thread keeps this copy up to date. */
std::mutex stateMutex;
bool stateActive = false;
QByteArray stateFolder;

void PublishState()
{
	Controller *c = Controller::Instance();
	const Session *s = c->CurrentOrLast();
	std::lock_guard<std::mutex> lock(stateMutex);
	stateActive = c->Running();
	stateFolder = s ? s->Folder().toUtf8() : QByteArray();
}

void ProcGetState(void *, calldata_t *cd)
{
	std::lock_guard<std::mutex> lock(stateMutex);
	calldata_set_bool(cd, "active", stateActive);
	calldata_set_string(cd, "folder", stateFolder.constData());
}

/* Markers from other threads: the time is taken at once, the marker is set
 * on the main thread */
void AddMarkerNow(const QString &preset)
{
	const uint64_t ts = os_gettime_ns();
	OnMainThread([ts, preset] { Controller::Instance()->AddMarker(ts, preset); });
}

bool StateActive()
{
	std::lock_guard<std::mutex> lock(stateMutex);
	return stateActive;
}

void ProcAddMarker(void *, calldata_t *cd)
{
	AddMarkerNow(QString::fromUtf8(calldata_string(cd, "name")));
	calldata_set_bool(cd, "active", StateActive());
}

/* ---- obs-websocket vendor requests (for Streamer.bot and others) ----
 * The same calls as obs-websocket's lib/obs-websocket-api.h, made through
 * the proc handler that obs-websocket publishes. */
typedef void (*VendorRequestFn)(obs_data_t *request, obs_data_t *response, void *priv);
struct VendorCallback {
	VendorRequestFn callback;
	void *priv;
};
proc_handler_t *websocketPh = nullptr;
void *vendor = nullptr;

void VendorAddMarker(obs_data_t *request, obs_data_t *response, void *)
{
	QString preset = QString::fromUtf8(obs_data_get_string(request, "preset"));
	if (preset.isEmpty())
		preset = QString::fromUtf8(obs_data_get_string(request, "name"));
	AddMarkerNow(preset);
	obs_data_set_bool(response, "active", StateActive());
}

void VendorStart(obs_data_t *, obs_data_t *response, void *)
{
	OnMainThread([] { Controller::Instance()->StartManual(); });
	obs_data_set_bool(response, "ok", true);
}

void VendorStop(obs_data_t *, obs_data_t *response, void *)
{
	OnMainThread([] { Controller::Instance()->StopManual(); });
	obs_data_set_bool(response, "ok", true);
}

void VendorToggle(obs_data_t *, obs_data_t *response, void *)
{
	OnMainThread([] { Controller::Instance()->Toggle(); });
	obs_data_set_bool(response, "ok", true);
}

void VendorGetState(obs_data_t *, obs_data_t *response, void *)
{
	std::lock_guard<std::mutex> lock(stateMutex);
	obs_data_set_bool(response, "active", stateActive);
	obs_data_set_string(response, "folder", stateFolder.constData());
}

bool VendorRegisterRequest(const char *type, VendorRequestFn fn)
{
	VendorCallback cb = {fn, nullptr};
	calldata_t cd;
	calldata_init(&cd);
	calldata_set_string(&cd, "type", type);
	calldata_set_ptr(&cd, "callback", &cb);
	calldata_set_ptr(&cd, "vendor", vendor);
	proc_handler_call(websocketPh, "vendor_request_register", &cd);
	const bool ok = calldata_bool(&cd, "success");
	calldata_free(&cd);
	return ok;
}

void RegisterWebsocketVendor()
{
	calldata_t cd;
	calldata_init(&cd);
	if (proc_handler_call(obs_get_proc_handler(), "obs_websocket_api_get_ph", &cd))
		websocketPh = static_cast<proc_handler_t *>(calldata_ptr(&cd, "ph"));
	calldata_free(&cd);
	if (!websocketPh)
		return; /* obs-websocket is not there */

	calldata_init(&cd);
	calldata_set_string(&cd, "name", "dragonstems");
	proc_handler_call(websocketPh, "vendor_register", &cd);
	vendor = calldata_ptr(&cd, "vendor");
	calldata_free(&cd);
	if (!vendor)
		return;
	VendorRegisterRequest("AddMarker", VendorAddMarker);
	VendorRegisterRequest("Start", VendorStart);
	VendorRegisterRequest("Stop", VendorStop);
	VendorRegisterRequest("Toggle", VendorToggle);
	VendorRegisterRequest("GetState", VendorGetState);
	obs_log(LOG_INFO, "obs-websocket requests registered (vendor 'dragonstems')");
}

void EmitVendorEvent(const char *type, obs_data_t *data)
{
	if (!websocketPh || !vendor)
		return;
	calldata_t cd;
	calldata_init(&cd);
	calldata_set_ptr(&cd, "vendor", vendor);
	calldata_set_string(&cd, "type", type);
	calldata_set_ptr(&cd, "data", data);
	proc_handler_call(websocketPh, "vendor_event_emit", &cd);
	calldata_free(&cd);
}

/* ---- one hotkey per marker preset: dragonstems.marker.<id> ---- */
struct MarkerHotkey {
	QString presetId;
	obs_hotkey_id id;
	QString *data; /* the preset id for the callback */
};
std::vector<MarkerHotkey> markerHotkeys;
obs_data_t *savedMarkerHotkeys = nullptr; /* bindings from hotkeys.json */

void MarkerHotkeyPressed(void *data, obs_hotkey_id, obs_hotkey_t *, bool pressed)
{
	if (pressed)
		AddMarkerNow(*static_cast<QString *>(data));
}

QByteArray MarkerHotkeyDescription(const MarkerPreset &p)
{
	return QString::fromUtf8(obs_module_text("Hotkey.Marker")).arg(p.name).toUtf8();
}

void SyncMarkerHotkeys()
{
	const QList<MarkerPreset> &presets = Settings::Get().markerPresets;
	for (size_t i = markerHotkeys.size(); i-- > 0;) {
		bool keep = false;
		for (const MarkerPreset &p : presets)
			keep = keep || p.id == markerHotkeys[i].presetId;
		if (!keep) {
			obs_hotkey_unregister(markerHotkeys[i].id);
			delete markerHotkeys[i].data;
			markerHotkeys.erase(markerHotkeys.begin() + (ptrdiff_t)i);
		}
	}
	for (const MarkerPreset &p : presets) {
		bool found = false;
		for (MarkerHotkey &h : markerHotkeys) {
			if (h.presetId == p.id) {
				found = true;
				obs_hotkey_set_description(h.id, MarkerHotkeyDescription(p).constData());
			}
		}
		if (found)
			continue;
		MarkerHotkey h;
		h.presetId = p.id;
		h.data = new QString(p.id);
		const QByteArray name = (QStringLiteral("dragonstems.marker.") + p.id).toUtf8();
		h.id = obs_hotkey_register_frontend(name.constData(), MarkerHotkeyDescription(p).constData(),
						    MarkerHotkeyPressed, h.data);
		if (savedMarkerHotkeys) {
			obs_data_array_t *keys = obs_data_get_array(savedMarkerHotkeys, p.id.toUtf8().constData());
			if (keys)
				obs_hotkey_load(h.id, keys);
			obs_data_array_release(keys);
		}
		markerHotkeys.push_back(h);
	}
}

void UnregisterMarkerHotkeys()
{
	for (MarkerHotkey &h : markerHotkeys) {
		obs_hotkey_unregister(h.id);
		delete h.data;
	}
	markerHotkeys.clear();
	obs_data_release(savedMarkerHotkeys);
	savedMarkerHotkeys = nullptr;
}

bool HotkeyStart(void *, obs_hotkey_pair_id, obs_hotkey_t *, bool pressed)
{
	if (!pressed || Controller::Instance()->Running())
		return false;
	OnMainThread([] { Controller::Instance()->StartManual(); });
	return true;
}

bool HotkeyStop(void *, obs_hotkey_pair_id, obs_hotkey_t *, bool pressed)
{
	if (!pressed || !Controller::Instance()->Running())
		return false;
	OnMainThread([] { Controller::Instance()->StopManual(); });
	return true;
}

QString HotkeyFile()
{
	char *path = obs_module_config_path("hotkeys.json");
	QString result = QString::fromUtf8(path);
	bfree(path);
	return result;
}

void LoadHotkeys()
{
	obs_data_t *data = obs_data_create_from_json_file(HotkeyFile().toUtf8().constData());
	if (!data)
		return;
	obs_data_array_t *start = obs_data_get_array(data, "start");
	obs_data_array_t *stop = obs_data_get_array(data, "stop");
	obs_hotkey_pair_load(hotkeys, start, stop);
	obs_data_array_release(start);
	obs_data_array_release(stop);
	obs_data_release(savedMarkerHotkeys);
	savedMarkerHotkeys = obs_data_get_obj(data, "markers");
	obs_data_release(data);
}

void SaveHotkeys()
{
	if (hotkeys == OBS_INVALID_HOTKEY_PAIR_ID)
		return;
	obs_data_array_t *start = nullptr, *stop = nullptr;
	obs_hotkey_pair_save(hotkeys, &start, &stop);
	obs_data_t *data = obs_data_create();
	obs_data_set_array(data, "start", start);
	obs_data_set_array(data, "stop", stop);
	obs_data_t *markers = obs_data_create();
	if (savedMarkerHotkeys)
		obs_data_apply(markers, savedMarkerHotkeys); /* presets of other setups stay */
	for (const MarkerHotkey &h : markerHotkeys) {
		obs_data_array_t *keys = obs_hotkey_save(h.id);
		obs_data_set_array(markers, h.presetId.toUtf8().constData(), keys);
		obs_data_array_release(keys);
	}
	obs_data_set_obj(data, "markers", markers);
	obs_data_release(markers);
	const QString file = HotkeyFile();
	QDir().mkpath(QFileInfo(file).absolutePath());
	obs_data_save_json_safe(data, file.toUtf8().constData(), "tmp", "bak");
	obs_data_release(data);
	obs_data_array_release(start);
	obs_data_array_release(stop);
}

/* Tell DragonDock about the dock, if it is there (docs/integration.md of
 * DragonDock). Without DragonDock the call simply returns false. */
void RegisterWithDragonDock()
{
	calldata_t cd;
	calldata_init(&cd);
	const bool active = proc_handler_call(obs_get_proc_handler(), "dragondock_get_api", &cd) &&
			    calldata_int(&cd, "version") >= 1 && calldata_bool(&cd, "active");
	calldata_free(&cd);
	if (!active)
		return;

	calldata_init(&cd);
	calldata_set_string(&cd, "id", DockId);
	calldata_set_string(&cd, "options", "{\"owner\":\"dragonstems\"}");
	proc_handler_call(obs_get_proc_handler(), "dragondock_register_dock", &cd);
	calldata_free(&cd);
	obs_log(LOG_INFO, "Status dock registered with DragonDock");
}

void SourceRenamed(void *, calldata_t *cd)
{
	const QString from = QString::fromUtf8(calldata_string(cd, "prev_name"));
	const QString to = QString::fromUtf8(calldata_string(cd, "new_name"));
	OnMainThread([from, to] { Settings::Get().RenameSource(from, to); });
}

void FrontendEvent(enum obs_frontend_event event, void *)
{
	Controller *c = Controller::Instance();
	switch (event) {
	case OBS_FRONTEND_EVENT_RECORDING_STARTED:
		c->SetRecording(true);
		break;
	case OBS_FRONTEND_EVENT_RECORDING_STOPPING:
	case OBS_FRONTEND_EVENT_RECORDING_STOPPED:
		c->SetRecording(false);
		break;
	case OBS_FRONTEND_EVENT_STREAMING_STARTED:
		c->SetStreaming(true);
		break;
	case OBS_FRONTEND_EVENT_STREAMING_STOPPING:
	case OBS_FRONTEND_EVENT_STREAMING_STOPPED:
		c->SetStreaming(false);
		break;
	case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGING:
		/* The run holds the sources of this collection */
		c->Shutdown(false);
		break;
	case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGED:
		c->Resume();
		break;
	case OBS_FRONTEND_EVENT_EXIT:
		c->Shutdown(true);
		SaveHotkeys();
		break;
	default:
		break;
	}
}

} // namespace

MODULE_EXPORT const char *obs_module_name(void)
{
	return obs_module_text("PluginName");
}

MODULE_EXPORT const char *obs_module_description(void)
{
	return obs_module_text("Description");
}

bool obs_module_load(void)
{
	Settings::Get().Load();

	proc_handler_t *ph = obs_get_proc_handler();
	proc_handler_add(ph, "void dragonstems_get_api(out int version)", ProcGetApi, nullptr);
	proc_handler_add(ph, "void dragonstems_start()", ProcStart, nullptr);
	proc_handler_add(ph, "void dragonstems_stop()", ProcStop, nullptr);
	proc_handler_add(ph, "void dragonstems_get_state(out bool active, out string folder)", ProcGetState, nullptr);
	proc_handler_add(ph, "void dragonstems_add_marker(in string name, out bool active)", ProcAddMarker, nullptr);

	obs_log(LOG_INFO, "plugin loaded successfully (version %s)", PLUGIN_VERSION);
	return true;
}

void obs_module_post_load(void)
{
	dock = new StemsDock(MainWindow());
	QObject::connect(dock, &StemsDock::SettingsRequested, [] { OpenSettings(); });
	if (!obs_frontend_add_dock_by_id(DockId, obs_module_text("Dock.Title"), dock))
		obs_log(LOG_WARNING, "Could not add the status dock");
	else
		RegisterWithDragonDock();

	auto *action = static_cast<QAction *>(obs_frontend_add_tools_menu_qaction(obs_module_text("Menu")));
	QObject::connect(action, &QAction::triggered, [] { OpenSettings(); });

	hotkeys = obs_hotkey_pair_register_frontend("dragonstems.start", obs_module_text("Hotkey.Start"),
						    "dragonstems.stop", obs_module_text("Hotkey.Stop"), HotkeyStart,
						    HotkeyStop, nullptr, nullptr);
	LoadHotkeys();
	SyncMarkerHotkeys();
	QObject::connect(Controller::Instance(), &Controller::SettingsApplied, [] { SyncMarkerHotkeys(); });

	RegisterWebsocketVendor();
	QObject::connect(Controller::Instance(), &Controller::MarkerAdded, [](const QString &name, double seconds) {
		obs_data_t *data = obs_data_create();
		obs_data_set_string(data, "name", name.toUtf8().constData());
		obs_data_set_double(data, "time_s", seconds);
		EmitVendorEvent("MarkerAdded", data);
		obs_data_release(data);
	});

	signal_handler_connect(obs_get_signal_handler(), "source_rename", SourceRenamed, nullptr);
	obs_frontend_add_event_callback(FrontendEvent, nullptr);
	QObject::connect(Controller::Instance(), &Controller::Changed, [] { PublishState(); });
	Controller::Instance()->SettingsChanged();

#ifdef DRAGONSTEMS_UI_GRAB
	/* Test builds only: save the dialog and the dock as pictures */
	const QString grabDir = qEnvironmentVariable("DRAGONSTEMS_UI_GRAB");
	if (!grabDir.isEmpty()) {
		QTimer::singleShot(5000, [grabDir] {
			OpenSettings();
			{
				const QRect f = dialog->frameGeometry(), a = dialog->screen()->availableGeometry();
				obs_log(LOG_INFO, "grab: dialog frame %d,%d %dx%d on screen %d,%d %dx%d", f.x(), f.y(),
					f.width(), f.height(), a.x(), a.y(), a.width(), a.height());
			}
			auto *tabs = dialog->findChild<QTabWidget *>(QString(), Qt::FindDirectChildrenOnly);
			for (int i = 0; tabs && i < tabs->count(); i++) {
				tabs->setCurrentIndex(i);
				dialog->grab().save(grabDir + QStringLiteral("/settings-%1.png").arg(i));
				auto *inner = tabs->currentWidget()->findChild<QTabWidget *>();
				if (inner) {
					inner->setCurrentIndex(1);
					dialog->grab().save(grabDir + QStringLiteral("/settings-%1b.png").arg(i));
					inner->setCurrentIndex(0);
				}
			}
			dialog->close();
			dock->resize(420, 560);
			dock->grab().save(grabDir + QStringLiteral("/dock-idle.png"));
			Controller::Instance()->StartManual();
			QTimer::singleShot(2500, [] { Controller::Instance()->AddMarker(os_gettime_ns(), QString()); });
			QTimer::singleShot(3000, [] {
				Controller::Instance()->AddMarker(os_gettime_ns(), QStringLiteral("highlight"));
			});
			QTimer::singleShot(4000, [grabDir] {
				auto *big = new StemsDock();
				big->resize(440, 620);
				big->show();
				QTimer::singleShot(300, [big, grabDir] {
					big->grab().save(grabDir + QStringLiteral("/dock-big.png"));
					big->deleteLater();
				});
				dock->grab().save(grabDir + QStringLiteral("/dock-running.png"));
				Controller::Instance()->StopManual();
			});
			QTimer::singleShot(8000, [grabDir] {
				/* Edit after the run: the files are rewritten */
				if (Session *run = Controller::Instance()->EditableSession()) {
					const QList<RunMarker> m = run->Markers();
					if (m.size() >= 2) {
						run->UpdateMarker(m[0].id, 1.0, QStringLiteral("Umbenannt"),
								  QStringLiteral("#3BA55D"));
						run->RemoveMarker(m[1].id);
					}
					run->AddMarkerAt(0.5, QStringLiteral("Nachher"), QStringLiteral("#3D8BFD"));
				}
				auto *big = new StemsDock();
				big->resize(440, 620);
				big->show();
				QTimer::singleShot(300, [big, grabDir] {
					big->grab().save(grabDir + QStringLiteral("/dock-after.png"));
					big->deleteLater();
				});
			});
		});
	}
#endif
}

void obs_module_unload(void)
{
	signal_handler_disconnect(obs_get_signal_handler(), "source_rename", SourceRenamed, nullptr);
	obs_frontend_remove_event_callback(FrontendEvent, nullptr);
	if (hotkeys != OBS_INVALID_HOTKEY_PAIR_ID)
		obs_hotkey_pair_unregister(hotkeys);
	UnregisterMarkerHotkeys();
	obs_log(LOG_INFO, "plugin unloaded");
}
