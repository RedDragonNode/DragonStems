# DragonStems integration interface

Other plugins and scripts can start and stop DragonStems and ask whether it is recording. Nothing links against DragonStems: everything goes through the **global proc handler** of libobs. If DragonStems is missing, `proc_handler_call` returns `false` and the caller goes on without it.

**Interface version: 1**

| Proc | Purpose |
|---|---|
| `void dragonstems_get_api(out int version)` | Interface version. |
| `void dragonstems_start()` | Starts a run by hand, like the Start button in the dock. Safe to call from any thread; the run starts on the Qt main thread shortly after the call returns. |
| `void dragonstems_stop()` | Ends a run started by hand. If the OBS recording, the stream or DragonCast started the run, it ends now and stays stopped until that trigger ends and comes back. Safe to call from any thread. |
| `void dragonstems_add_marker(in string name, out bool active)` | Sets a marker now in the running run. `name` is a marker kind (its id or name, case ignored), any other text (used as the marker's name), or empty (the first marker kind). `active` tells whether a run was recording when called; without one the marker is dropped. The time is taken at the call, from any thread. |
| `void dragonstems_get_state(out bool active, out string folder)` | `active` is true while a run is recording or finishing its files. `folder` is the folder of the current run, or of the last one, or empty. Safe to call from any thread. |

DragonStems registers the procs in `obs_module_load`. It is a module named `dragonstems`, so `obs_get_module("dragonstems")` tells whether it is loaded.

```cpp
static bool DragonStemsRecording()
{
	calldata_t cd;
	calldata_init(&cd);
	bool active = false;
	if (proc_handler_call(obs_get_proc_handler(), "dragonstems_get_state", &cd))
		active = calldata_bool(&cd, "active");
	calldata_free(&cd);
	return active;
}
```

## Hotkeys

DragonStems registers the hotkey pair `dragonstems.start` / `dragonstems.stop` ("DragonStems: start recording" / "stop recording" in the OBS hotkey settings). They do the same as the two procs.

Every marker kind gets its own hotkey `dragonstems.marker.<id>` ("DragonStems: marker '…'"). The id is shown next to the marker kind in the settings; the default kinds are `marker` and `highlight`.

## obs-websocket (Streamer.bot and others)

DragonStems registers the obs-websocket vendor `dragonstems`. Send `CallVendorRequest` with `vendorName` `dragonstems` and one of these `requestType`s:

| requestType | requestData | responseData |
|---|---|---|
| `AddMarker` | `{"preset": "Highlight"}` or `{"name": "Any name"}`, both optional | `{"active": true}` (false: nothing was recording, the marker is dropped) |
| `Start` / `Stop` / `Toggle` | – | `{"ok": true}` |
| `GetState` | – | `{"active": bool, "folder": string}` |

DragonStems also emits the vendor event `MarkerAdded` with `{"name": string, "time_s": number}`.

In Streamer.bot: sub-action *OBS Raw* with the request above, or *OBS → Trigger Hotkey By Name* with `dragonstems.marker.<id>`.

## Marker files

When a run ends, and whenever a marker is renamed afterwards in the dock, DragonStems writes:

- `markers.csv` in REAPER's marker list format (`#,Name,Start,End,Length,Color`, Start in seconds),
- `markers-audacity.txt`, an Audacity label track,
- the `markers` array in `dragonstems-run.json` (`name`, `time_s`, `time`, `color`),
- cue points with labels (`cue ` + `LIST/adtl/labl` chunks) at the end of every WAV/RF64 stem, unless turned off in the settings.

Times count from the common start of the run's files. MP4 video stems get each marker as a chapter at the moment it is set (OBS' hybrid MP4 output places it on the latest video frame, so it can be a few frames later); edits after the run do not reach them.

## What DragonStems uses from other Dragon plugins

All of it is looked up at runtime; DragonStems works without these plugins.

- **DragonCast**: canvases are libobs canvases, so DragonStems lists every canvas that is not the main one and not ephemeral, with its scenes (`obs_enum_canvases`). For "start with DragonCast recordings" it watches for active outputs named `dragoncast-<id>` (DragonCast's recording outputs). DragonCast itself is not changed.
- **DragonDock**: if `dragondock_get_api` answers, the status dock `dragonstems-status` is registered with `dragondock_register_dock`; see DragonDock's `docs/integration.md`.
