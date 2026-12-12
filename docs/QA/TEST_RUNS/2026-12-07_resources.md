# Stage 02 standalone resource measurements

This work adds resource measurements to the existing native WebView harness. Production source was preserved. All external authentication, game data, persistence, and cleaner operations remain offline test doubles. No game, driver, mapper, injection, or anti-cheat operation was executed.

## Completed work and observed finding

Three separate runs completed 12 open/close cycles each. Login and settings were measured without handle snapshots, followed by a login run with handle-type snapshots and settling measurements. Each run also recovered the browser every third cycle. All 36 startup/shutdown cycles and 12 recovery checks passed. Shutdown checks require the menu thread to have joined before inspecting null WebView/controller/environment pointers, removed input hooks, and the closed message queue. These checks cover explicit host ownership, not all resources internal to Windows or WebView2.

APP-023 remains an observed resource finding with an unconfirmed cause. The results do not justify a claim of no leaks. No production change was made solely to lower a counter.

| Measurement | Login | Settings | Login with handle snapshots |
|---|---|---|---|
| Run duration through final closed sample | 144,516 ms | 120,641 ms | 115,328 ms |
| Closed handles, cycle 2 to cycle 11 | 235 to 244 | 233 to 245 | 237 to 295 |
| Closed GDI objects, cycles 2–11 | 12 throughout | 12 throughout | 12 throughout |
| Closed USER objects, cycles 2–11 | 4 throughout | 4 throughout | 4 throughout |
| Private memory change, cycle 2 to cycle 11 | +1,040,384 bytes | −49,152 bytes | +454,656 bytes |
| Median sampled idle host CPU, percent of one core | 1.55% | 0% | 0% |
| Lifecycle result | exit 0 | exit 0 | exit 0 |

The first two cycles are excluded from the table's closed-resource comparison as warmup. These are observations over a short workload, not a measured warmup-completion guarantee. Idle intervals are approximately one second, and process CPU counters have finite resolution. A zero sample does not mean the process performs no work. CPU, private memory, working set, GDI, USER, and handles refer only to the native host. Browser-child memory, GPU activity, total machine load, and long-running stability were not profiled. The different runs are not a controlled optimization comparison.

In the instrumented run, handles fell from 295 at the final closed sample to 293 after five seconds and 291 after thirty seconds. Private bytes fell from 3,874,816 to 3,784,704. GDI/USER remained 12/4. Thus some resources were released later, while the measured handle increase had not fully disappeared at the end of the observation.

Handle-type snapshots show process entries rising from 5 at cycle 2 to 17 at cycle 11, event entries from 30 to 41, and unclassified entries from 104 to 127. After thirty seconds, process/event entries were 16/40. These snapshots describe object types and do not identify their allocation stacks or owning module. They must not be interpreted as proof that the host, SDK, or a particular callback caused the increase.

A separate no-browser control repeatedly captured/freed twelve handle snapshots. It recorded 115 handles before and after every operation and exited 0. This control did not reproduce snapshot-induced handle retention without WebView. It does not eliminate observer effects or timing changes during a browser workload. Further ownership tracing and a longer plateau test remain necessary for APP-023.

Startup times varied noticeably during these runs. The largest initial-run login sample was 17,250 ms; settings reached 15,781 ms. Existing stage logs distinguish environment, controller, navigation, and bridge readiness. These measurements do not certify a universal startup bound or close the wider startup-performance investigation.

## Implementation and commands

Changed tools are menu_startup_harness.cpp and test_menu_startup.ps1. New tools are menu_resource_checks.h and summarize_menu_resources.py. The production host is compiled into the existing standalone harness. No shipping executable was rebuilt or replaced.

The resource helper records a baseline and ready/idle/closed samples for each cycle. The diagnostic pass also records handle-type counts and five/thirty-second settling samples. Snapshot data excludes object names, addresses, process memory dumps, and credentials. The documented Windows process-snapshot APIs supply handle entries; all created walk markers and snapshots are freed and their return values checked. [Microsoft PSS_HANDLE_ENTRY documentation](https://learn.microsoft.com/en-us/windows/win32/api/processsnapshot/ns-processsnapshot-pss_handle_entry), [PssCaptureSnapshot documentation](https://learn.microsoft.com/en-us/windows/win32/api/processsnapshot/nf-processsnapshot-psscapturesnapshot).

Use the compiler environment recorded in 2026-12-07_stage02_followup.md. The build script runs rc and cl /W3 /MT /EHsc with the bundled WebView2 headers/loader, actual host and embedded resources. Resource sampling additionally links psapi.lib through the helper's pragma and the Windows snapshot APIs through kernel32. These harness builds and runtime runs exited 0. There were no compiler warnings in the observed harness build output. This is not a full application build result.

```powershell
tools/test_menu_startup.ps1 -OutputDirectory "$env:TEMP\nexus-resource-login" -Mode soak-login -Cycles 12
tools/test_menu_startup.ps1 -OutputDirectory "$env:TEMP\nexus-resource-settings" -Mode soak-settings -Cycles 12
tools/test_menu_startup.ps1 -OutputDirectory "$env:TEMP\nexus-resource-control" -Mode resource-probe -Cycles 12
py -3 tools/summarize_menu_resources.py "$env:TEMP\nexus-resource-login\resources.csv" 12
```

The current soak modes include type snapshots and settling samples. The first two recorded runs preceded that diagnostic addition. Their uninstrumented CSVs remain separate evidence; rerunning the current command is not an exact replay of the earlier instrumentation level. Run modes sequentially for easier interpretation. The cycle count is restricted to 4–50. Snapshot-control mode creates no browser.

The summary tool validates complete cycle coverage, stage order, nonnegative metrics, and monotonic elapsed/CPU counters before calculating statistics. It does not classify a rising counter as a leak automatically. Actual complete CSVs passed; a missing final row, negative handle count, and backwards timestamp were each rejected with exit 1.

## Evidence, rollback, and remaining scope

Raw CSVs, per-stage logs, runtime results, summary JSON, diagnostic settling/type data, and final checks are stored in the adjacent 2026-12-07_resources directory. The resource control log records all twelve before/after pairs. No screenshot is claimed for these counter measurements.

Pre-work files and HEAD are preserved in C:/Users/hgjk/AppData/Local/Temp/nexus-resources-60008aa50ca6412e9154242988160271. This checkpoint includes the host, test harness/script, and tracking documents. Build/run directories are beneath it. To roll back this unit, compare against later edits, restore the harness/script and tracking files from that checkpoint, and remove the two newly added resource tools only if they remain unmodified. Production source requires no rollback for this unit. The checkpoint is temporary storage and is not a repository-wide backup.

Stage 02 remains PARTIAL. APP-023 needs allocation/ownership tracing and longer observation. Broader shared-configuration mutation safety, successful delayed-controller tests, dependency inventory, physical DPI validation, and release gates retain their open status. No release candidate or whole-process leak-free claim is supported.

02 | Resource measurements and APP-023 investigation | Standalone harness, sampling/summary tools, trackers | Harness build exit 0 | 36 cycles, 12 recoveries, type/settling samples, snapshot control, invalid-summary checks | Standalone only; game/overlay PID and player count not applicable | Measurements VERIFIED; cause PARTIAL | Attribute retained handles, shared configuration synchronization
