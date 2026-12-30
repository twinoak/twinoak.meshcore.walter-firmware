// The console (task p0-03): bytes from the module's USB port in, lines parsed (parser.h), the
// commands run against RadioPins, Health and - from task p1-02 - the radio over the box link, text
// out. Portable: the platform gives it the bytes and a TextOut; host_test/ gives it fake pins, a
// scripted radio and a string, and runs a few thousand random command sequences through it to show
// that no sequence can break a pin rule.
//
// Behaviour as the agent firmware's console: a `>` prompt, typed characters echoed (so leave
// local echo off), backspace honoured, CR, LF and CR LF all end a line, a refusal is one line
// beginning `error:` that names what was wrong. docs/console.md describes it.
//
// Task p3-03 made it one thing. One grammar (parser.h), one table of commands with one line of
// help each (commands.h), one document held to that table by a host test, one settings store
// (core/settings/settings.h) whose secrets no command prints, and one ring of the last few
// kilobytes this port said (log_ring.h) that `dump` prints. **Everything the console prints goes
// through print() or printf()** - there is no third way out - which is what makes the ring whole
// and what lets one test grep every line of every command for a secret.
#pragma once

#include <cstddef>

#include "core/board/radio_pins.h"
#include "core/board/slot.h"
#include "core/console/agent_loop_probe.h"
#include "core/console/agent_probe.h"
#include "core/console/commands.h"
#include "core/console/heap_report.h"
#include "core/console/log_ring.h"
#include "core/console/mesh_probe.h"
#include "core/console/modem_trace.h"
#include "core/console/parser.h"
#include "core/console/report_source.h"
#include "core/cycle/agent_attention.h"
#include "core/cycle/duty_cycle.h"
#include "core/cycle/modem_put_down.h"
#include "core/cycle/modem_unanswered.h"
#include "core/cycle/wake_cycle.h"
#include "core/settings/settings.h"
#include "core/flasher/flasher.h"
#include "core/health/coredump.h"
#include "core/health/health.h"
#include "core/image/receive.h"
#include "core/image/store.h"
#include "core/link/client/client.h"
#include "core/net/client.h"
#include "core/net/socket_rotation.h"
#include "core/net/trust.h"
#include "core/provision/provision.h"
#include "core/supervisor/supervisor.h"
#include "core/update/journal.h"
#include "core/update/radio_update.h"
#include "core/update/scanner_session.h"
#include "core/update/fetch.h"
#include "core/update/self_update.h"
#include "core/console/uplink_probe.h"
#include "core/uplink/policy.h"
#include "interfaces/clock.h"
#include "interfaces/restart.h"
#include "interfaces/scratch.h"
#include "interfaces/text_out.h"

namespace core {
namespace console {

class Console final : public ReportSource {
 public:
  // The image store and the USB transfer (task p2-02) are pointers and not references because a
  // build can be without them: platform::FlashPartition::begin() fails when the partition table
  // has no `rakfw`, and main/ then hands over nothing rather than a store over a region that is
  // not there. The `image ...` commands say so in one line instead of pretending. The radio's
  // update and its journal (task p2-03) are the same: no `journal` partition, no update; and the
  // Walter's own update (task p2-04) needs both the store (its bad list) and the journal.
  Console(interfaces::TextOut& out, board::RadioPins& pins, health::Health& health,
          interfaces::Clock& clock, interfaces::Restart& restart, link::client::Client& radio,
          board::SlotLock& slots, image::Store* images = nullptr,
          image::Receiver* receiver = nullptr, update::RadioUpdate* update = nullptr,
          update::Journal* journal = nullptr, update::SelfUpdate* self = nullptr,
          supervisor::Supervisor* supervisor = nullptr,
          uplink::UplinkPolicy* uplink = nullptr,
          // The HTTPS client (task p3-02): the client for `http get`, the fetch of a release
          // for `fetch`, the trust loader for `trust tls`. A build without a store has no fetch.
          net::Client* http = nullptr, update::Fetch* fetch = nullptr,
          net::TrustLoader* trust = nullptr,
          // The settings (task p3-03) and the server a self-update's trial must reach, which is
          // what `server.url` sets. Both pointers: a build whose `nvs` partition would not open
          // has no store, and `get` and `set` then say so in one line instead of pretending that
          // what was typed was kept.
          settings::Settings* settings = nullptr,
          update::UplinkCheck* server = nullptr,
          // The duty cycle (task p3-04): `wake`, `power`, `sleep now`, `sleep <seconds>` and
          // `stay`. A pointer like the rest: a build without it answers in one line. **It is
          // the only thing in this firmware that sleeps**, and the console is the only thing
          // that drives it until the wake cycle exists (task p3-05).
          cycle::DutyCycle* duty = nullptr,
          // One whole wake (task p3-05): `cycle now` and `cycle dry`. A pointer like the rest;
          // a build without it answers in one line. **The wake cycle is what reaches sleep by
          // itself**, and with a USB host on the port the console runs beside it.
          cycle::WakeCycle* cycle = nullptr,
          // The battery as the radio reports it (task p5-03): `rak provision` refuses on a low
          // or falling reading by the radio update's rule and accepts an unknown one, as
          // `--first-install` does. nullptr is "unknown".
          update::BatterySource* battery = nullptr,
          // The mesh client behind `rak mesh status` (task p4-02): the probe is
          // components/agent/'s, over LinkMesh and the link; core/ sees only the seam
          // (core/console/mesh_probe.h). A build without one answers in one line.
          MeshProbe* mesh = nullptr,
          // The agent's uplink behind `agent url` and `agent probe` (task p4-03): the probe is
          // components/agent/'s, over ModemUplink and the HTTPS client; core/ sees only the
          // seam (core/console/uplink_probe.h). A build without one answers in one line.
          UplinkProbe* agent = nullptr,
          // The agent's identity behind `agent id`, `agent heartbeat` and `agent obs` (task
          // p4-04): components/agent/'s, over the box link and the copied library, behind
          // core/console/agent_probe.h. A build without one answers in one line.
          AgentProbe* identity = nullptr,
          // The agent's loop behind `agent wake`, `agent jobs` and `agent state` (task p4-05):
          // components/agent/'s AgentBackend, behind core/console/agent_loop_probe.h. A build
          // without one - WALTER_AGENT=0, the null backend - answers in one line.
          AgentLoopProbe* loop = nullptr,
          // The socket rotation behind the connections `http get`, `fetch` and the agent make
          // (task p9-02): the one the modem's TLS socket runs, so that which id a connection
          // took and what its close accounting did can be read on the bench rather than guessed
          // at from a stall. core/ owns the rule (core/net/socket_rotation.h), so this is a
          // pointer to the real thing and not a seam. A build whose transport is not the modem's
          // - every host test but one, and WALTER_AGENT=0 - hands over nothing and the two
          // commands say nothing about sockets.
          const net::SocketRotation* sockets = nullptr,
          // The Walter's own idea of the time (task p9-04): what `lte up` gives the network's
          // time to, so that a console session has a clock of its own - the link's TIME_SET
          // (spec/LINK-PROTOCOL.md §5.4) and the update's clock check both read it, and until
          // this pointer existed only the wake cycle's step 6 and the agent's server time ever
          // filled it. A pointer like the rest; a build without one brings the uplink up and
          // says so in one line.
          cycle::NetworkClock* wall = nullptr,
          // The modem library's own TX/RX trace (task p10-06): the one thing that can say what
          // the modem was told and what it answered, switched on from here and gone at the next
          // boot. The hook is components/modem/'s - core/ may not name esp_log or the library's
          // tag (rail R12) - so this is a seam (core/console/modem_trace.h). A build without one
          // answers in one line.
          ModemTrace* trace = nullptr,
          // The heap as the chip keeps it (task p11-02): what `heap` prints, and the one line
          // `app_main` prints at boot. ESP-IDF's own `heap_caps_*` calls are platform/'s, so
          // this is a seam (core/console/heap_report.h). A build without one answers in one
          // line.
          HeapReport* heap = nullptr,
          // The `coredump` partition, read (task p11-03): what `coredump` prints and what
          // `coredump erase confirm` erases - the only thing in this firmware that does. It is
          // core/'s own reader over interfaces::FlashRegion, so a pointer to the real thing and
          // not a seam; a build whose table has no `coredump` hands over nothing and the command
          // says so in one line. It is the last of these pointers because it is the newest.
          health::CoreDump* dumps = nullptr,
          // Room borrowed for the length of one command (task p16-01,
          // interfaces/scratch.h): `rak say` takes 8 192 bytes of the heap to hold a scanner's
          // lines whole and hands them back before the prompt. A pointer like the rest; a build
          // that was given none answers in one line. It is the last of these because it is the
          // newest.
          interfaces::Scratch* scratch = nullptr,
          // A session of the radio as a scanner (task p16-03,
          // core/update/scanner_session.h): `rak session`. **The console's verb is one of the
          // session's two doors** (rail 6, and tools/check_rails.py's R20), the other being
          // task p16-04's job; nothing else in this firmware may begin one. A pointer like the
          // rest; a build with no store, no journal or no room to borrow has none and the
          // command says so in one line. It is the last of these because it is the newest.
          update::ScannerSession* session = nullptr);

  // How this boot happened, and the first prompt (the banner is printed by main before this).
  // Also where an update the journal says was in progress is taken up again (task p2-03):
  // resume() here, and tick() then drives it a step at a time, printing each transition. And
  // where the Walter's own update learns what this boot is (task p2-04): a trial, which tick()
  // then runs, or a rollback to record. And where the supervisor reads its retained record and
  // the journal (task p2-05), saying so when a stop is in force or the day's counts are not
  // empty - a unit found quiet should say what it has been doing before anybody asks.
  void begin();

  // One byte from the port. While a transfer is running (`image receive`) the bytes go to it
  // and not to the line editor: there is no echo and no prompt until it is over.
  void feed(char c);

  // Called when no byte arrived: a transfer whose other end has gone away is ended here, so that
  // a Walter whose cable was pulled mid-transfer does not sit mute for ever. The first call is
  // the main loop turning - the trial's first condition - and every call steps a trial.
  void tick();

  // One whole line, as if typed and ended. What feed() calls; tests call it directly.
  void runLine(const char* line);

  // What somebody else's blocking wait may run while it waits (task p4-04): the radio's port
  // read - so an EV_MESH_REPLY or an EV_ATTENTION that arrives inside the agent's reply wait is
  // one this end heard - and one turn of this console. **Not the line editor**: no byte is read
  // and no command is started, so a pump cannot run a command inside a command; and while a
  // command of this console is itself what is waiting, `tick()` is left alone too, because the
  // console is already on the stack. It is what `agent::WalterPlatform::delayMs` calls, and in
  // task p4-05 it is the library's own `pump` as well (docs/library.md §6 step 3).
  void pump();

  // One line the copied agent library formatted, into this port and into the ring `dump` prints
  // (task p4-04): the sink `mm::logSetSink` is given, through main/. The line arrives stamped
  // and with its own CR LF and is written as it is - the library's own rails are what keep a
  // payload, a reply body and a password out of it, and the one test that greps every line of
  // this console for a secret greps these too.
  void agentLine(const char* line);

  // ------------------------------------------------------------------ ReportSource (task p13-01)
  //
  // The eleven sections of `twinoak.report`, written by the very printers the commands use: the
  // section's lines go into `out` instead of into the port, and nothing else about them changes.
  // While one is being written **nothing is kept in the ring `dump` prints** - the report did not
  // print to the port, and a ring filled with the report of the last wake is a `log` section that
  // says nothing - and `pump()` is held to polling the radio, so that a wait inside `rak status`
  // cannot drive a transfer or a trial whose lines would land in the buffer.
  int sectionCount() const override;
  const char* sectionName(int i) const override;
  bool writeSection(const char* name, interfaces::TextOut& out) override;

  // ------------------------------------------------------------- the radio's base (task p20-03)
  //
  // **The one sequence of S-5a this build has.** It is a member of this object because it is
  // ~11 KB and the console has static storage; since S-5a gained its second way (2026-12-22) the
  // job `twinoak.fw.provision` runs the same seven steps, and main/ hands it this one - a second
  // Provision would be 11 KB more of .bss for a sequence that holds the slot either way, and the
  // slot lock is what makes *one at a time* true of the two callers together. The grant is still
  // the caller's to make, and this console is still the only place a **typed** verb becomes one
  // (rail R3b).
  provision::Provision& theRadiosBase() { return provision_; }

 private:
  // One name of the table above and the printer behind it. The printers are private members, so
  // the table is a member too.
  struct SectionDef {
    const char* name;
    void (Console::*write)();
  };
  static const SectionDef kSections[];
  static const int kSectionCount;
  // Set while a command of this console is on the stack, so that `pump()` leaves the console
  // alone while one is (task p4-04).
  class LineInProgress;

  // The slot a `rak ...` line is about (task p1-06), resolved once in runLine: an optional `@N`
  // after the word `rak`, `@0` without one. slotOk() is where a slot this adapter does not have
  // becomes one line of refusal; the selection itself is taken by whoever faces the radio - the
  // link client around each exchange, a SlotHold around a pin or an SWD command, the flasher
  // inside its own call.
  bool slotOk(board::Slot slot);

  void prompt();
  // The two ways anything of this console reaches the port, and the only two: both keep what
  // they printed in the ring that `dump` prints (log_ring.h). While a report section is being
  // written (writeSection) both go to that section's buffer instead, and keep nothing: the
  // bytes were never on the port.
  void print(const char* text);
  void printf(const char* format, ...) __attribute__((format(printf, 2, 3)));
  // Where print() and printf() put their bytes: the port, or the section being written.
  interfaces::TextOut& sink() { return report_ != nullptr ? *report_ : out_; }
  // A line nobody asked for - a boot's own lines, a resumed update's transitions, a trial's
  // steps - printed only at `log.level` and below (task p3-03). A reply and a refusal are never
  // gated: a person who typed a command gets an answer whatever the level says.
  bool says(settings::Level level) const;
  void help();
  void helpLine(const char* usage, const char* text);
  void status();
  // The link's own counters, in one line: `status` and `rak events` print the same one (task
  // p13-01 added it to the second, because the report's `radio` section is what answers how many
  // retries and timeouts this boot has had).
  void printLinkCounts();
  void reboots();
  // The heap now (task p11-02): the four figures of heap_report.h, and the sentence that says
  // which of them is the one a build is held to. Since task p16-05 it has one line more, the
  // module's PSRAM - which is no part of those figures and has one job.
  void heap();
  // `heap room` (task p16-05): the room a session's step lays its lines down in, taken exactly as
  // a session takes it - the PSRAM brought up, the pattern written and read back - its `room`
  // line printed, and the room given straight back. A Walter alone on a cable proves its PSRAM
  // with it.
  void heapRoom();
  // The one line about the external memory: its size and what is free of it, or that nothing has
  // brought it up in this boot, or that none was found.
  void printPsramLine();
  // The core dump the panic handler left behind (task p11-03): whether there is one, whether its
  // checksum holds, which slot's image wrote it, its panic line and its tasks - and the one
  // command in this firmware that erases one.
  void coreDump();
  void coreDumpErase();
  void pins();
  void rakReset();
  void rakKill(std::uint32_t seconds);
  void reboot();

  // The link (task p1-02). Each prints the decoded answer in words, or why there is none.
  void linkError(const char* what, link::client::Fault fault, std::uint8_t status);
  void rakHello();
  void rakPing();
  void rakStatus();
  void rakId();
  void rakTime();
  void rakTimeSet(std::uint32_t epoch);
  void rakPower();
  void rakEnv();
  void rakCli(const char* line, std::size_t size);
  void rakRequest(std::uint8_t req_type, const std::uint8_t* data, std::size_t size);
  void rakScope();
  void rakEvents();
  // The queued/seen/dropped/gaps line and the link's counters, taking nothing out of the queue:
  // the first thing `rak events` prints, and the whole of what the report's `radio` section asks
  // of it (task p13-01).
  void eventCounts();
  void rakText();
  // §9, the other direction (task p16-01): one line said to a scanner, its `ack`, and the lines
  // of the next five seconds printed whole out of room borrowed from the heap.
  void rakSay(const char* words, std::size_t size);
  // `rak session` (task p16-03): what the journal says, and a whole session of one step.
  void rakSession();
  void rakSessionRun(std::uint32_t seconds, const char* command, std::size_t size);
  // The one line the `room` entry, `rak session` and the journal's story all print.
  void printRoomLine(const update::RoomFigures& figures);
  void printSessionEntry(std::size_t number, const update::Entry& entry,
                         const update::SessionPayload& payload);
  void printEvent(const link::client::QueuedEvent& event, std::size_t number);
  void printBytes(const char* label, link::Bytes bytes);
  void printText(link::Text text);

  // The debug port (task p1-03).
  void rakSwdConnect();

  // The nRF52 behind the debug port (task p1-04): a session opened and closed inside the command,
  // the pins released on every exit path.
  void rakSwdId();
  void rakSwdMem(std::uint32_t address, std::uint32_t words);

  // The flasher (task p1-05): the bench's proof of erase, write and verify on real silicon.
  void rakFlashTest();
  void printFlashResult(const char* what, const flasher::Result& r);

  // The radio's base (task p5-03; spec/SYSTEM.md S-5a): `rak provision check`, and `rak
  // provision <radio> confirm` - the grant made here from the typed word, the sequence in
  // core/provision/, each step printed as it ends.
  class ProvisionPrinter;
  void rakProvisionCheck();
  void rakProvision(const char* radio, bool confirmed);
  void printProvisionStep(provision::Step step, const provision::Result& r);
  void printProvisionRefusal(const provision::Result& r);

  // The trust table (task p2-01): which release keys this build accepts, or that it accepts none.
  void trust();

  // The image store (task p2-02).
  bool imagesOk();  // false, with one error line, when this build has no store
  void imageList();
  void imageOneLine(const image::Record& record);
  // The base's two lines of `image list`, and `image verify base`, which re-runs check 5p over
  // the bytes in the Walter's flash (spec/FIRMWARE-MANIFEST.md §5, §4a).
  void baseLines(const image::Record& record);
  void verifyBase(const image::Record& record);
  void imageVerify(image::Which which);
  void imageErase(image::Which which);
  void imageBad();
  void imageReceive(image::Which which);
  void transferEnded();

  // The radio's update (task p2-03).
  bool updateOk();  // false, with one error line, when this build has no update machine
  void rakUpdate(update::Kind kind);
  void rakUpdateStatus();
  void driveUpdate();  // step() until terminal, printing each transition
  void printUpdateStep(const update::StepResult& s);
  void printUpdateOutcome();
  void printUpdateEntry(std::size_t number, const update::Entry& entry, const update::Payload& p);

  // The Walter's own update (task p2-04).
  bool selfOk();  // false, with one error line, when this build has no self-update
  void selfStatus();
  void selfReceive();
  void selfSwitch(bool radio_down);
  void selfConfirm();
  void selfReject();
  void printSelfBoot(update::SelfBoot boot);
  void printSelfStep(const update::SelfStep& s);
  void printSelfEntry(std::size_t number, const update::Entry& entry, const update::SelfPayload& p);
  // What ended the last trial (task p11-03): the reset that ended it and, when the dump was the
  // trial image's own, its panic line and the task that crashed.
  void printTrialEvidence(const update::SelfUpdate::LastTrial& trial);
  void printSlot(const char* label, const interfaces::OwnSlot& slot);

  // The supervisor (task p2-05).
  bool watchOk();  // false, with one error line, when this build has no supervisor
  void rakWatch();
  void rakWatchResetCaps();
  void rakLadder();
  // The mesh client (task p4-02).
  void rakMeshStatus(const char* key);
  void driveLadder();  // step() until the climb is over, printing each rung
  void printLadderStep(const supervisor::Step& s);
  void printIncident(std::size_t number, const supervisor::Incident& incident);
  void printRungsTried(std::uint8_t rungs);

  // The uplink (task p3-01). `lte` reads and nothing more; the other four act.
  bool lteOk();  // false, with one error line, when this build has no uplink
  void lte();
  void lteUp();
  void lteDown();
  void lteTime();
  void lteId();
  void printSignal(const interfaces::Signal& signal);
  void printPowerSaving(const interfaces::PowerSavingGrant& grant);
  void printNextTry();
  void printUnanswered();  // a modem call that was not answered (task p24-01)

  // The HTTPS client (task p3-02).
  bool httpOk();    // false, with one error line, when this build has no client
  bool uplinkUp();  // false, with one error line, when the uplink is not up ('lte up' first)
  void httpGet(const char* url);
  // The modem library's trace (task p10-06): `trace` reads, `trace modem on|off` acts. The two
  // secrets it must keep out of a line are read from the settings here, where they already are,
  // and go no further than the hook (core/trace/redact.h).
  bool traceOk();  // false, with one error line, when this build cannot trace
  void trace();
  void traceModem(bool on);
  void fetch(const char* base_url, image::Which which);
  void trustTls();
  // The socket rotation's counters (task p9-02), when this build has one: the ids the
  // connections made since `from` took, and then the whole boot's accounting. `http get` passes
  // the count it read before its own request and `one_request`, so it names its own connections;
  // `lte` passes 0 and gets the last few of the boot. Says nothing at all without a rotation.
  void printSockets(std::uint32_t from, bool one_request);

  // The agent's uplink (task p4-03). Neither prints the token: the probe's result has no field
  // for it, and `agent url` says *set* or *unset* as `get server.token` does.
  bool agentOk();  // false, with one error line, when this build has no agent uplink
  void agentUrl();
  void agentProbe();
  // The agent's identity (task p4-04). `agent id` reads the radio where it has to - one
  // IDENTITY and one `get radio`, and neither again while nothing has changed; the other two
  // ask it nothing unless `agent obs pull` says so.
  bool identityOk();
  void agentId();
  void agentHeartbeat();
  void agentObs(bool pull);
  // The agent's loop (task p4-05). `agent wake` wants the uplink up, as `agent probe` does.
  bool loopOk();
  void agentWake();
  void agentJobs();
  void agentState();
  void agentCalls();

  // One whole wake (task p3-05).
  bool cycleOk();  // false, with one error line, when this build has no wake cycle
  void cycleNow();
  void cycleDry();
  void printPass(const cycle::Pass& pass);
  void printWakeEntry(std::size_t number, const update::Entry& entry,
                      const cycle::WakePayload& p);

  // The duty cycle (task p3-04).
  bool dutyOk();  // false, with one error line, when this build has no duty cycle
  void wake();
  void power();
  // What `power` prints once the band is settled. `asked` is false for the report's `power`
  // section (task p13-01), which takes no reading and decides nothing: `power` itself asks the
  // radio for a reading and decides, and both of those change what the next wake sees.
  void printPower(const power::Decision& d, bool asked, bool had);
  void decideIfNeeded();  // a band for a sleep, from a reading, when this wake has none
  void sleepNow();
  void printSleepIfNow();
  void sleepFor(std::uint32_t seconds);
  void stay(bool on);
  void stall(bool word, std::uint8_t which);
  void printSleepResult(const cycle::SleepResult& r);
  void sayPutDownFirst();
  void printSleepEntry(std::size_t number, const update::Entry& entry, const cycle::Payload& p);

  // The settings (task p3-03).
  bool settingsOk();  // false, with one error line, when this build has no settings store
  void get(const settings::KeyDef& key);
  void getAll();
  void set(const settings::KeyDef& key, const char* value);
  void erase();
  // What must happen when a key changes, and the one place it happens: the console is what holds
  // the uplink policy, the server seam and the SWD clock, so it is what tells them. The table's
  // `effect` column says the same thing in words, for `help` and docs/console.md.
  void settingChanged(const settings::KeyDef& key);
  // Everything the settings are in force for at boot, before a person changes anything.
  void applySettings();
  void dump();
  void journal();
  void printJournalEntry(std::size_t number, const update::Entry& entry);
  void printSupervisorEntry(std::size_t number, const update::Entry& entry,
                            const supervisor::Payload& p);

  // The sections of `twinoak.report` that are more than one command, or are a command read
  // only (task p13-01). Each is in the table kSections.
  void sectionWakes() { wake(); }
  void sectionObservations() { agentObs(false); }
  void sectionRadio();
  void sectionPower();
  void sectionRestarts();

  interfaces::TextOut& out_;
  board::RadioPins& pins_;
  health::Health& health_;
  interfaces::Clock& clock_;
  interfaces::Restart& restart_;
  link::client::Client& radio_;
  board::SlotLock& slots_;
  image::Store* images_ = nullptr;
  image::Receiver* receiver_ = nullptr;
  update::RadioUpdate* update_ = nullptr;
  update::Journal* journal_ = nullptr;
  update::SelfUpdate* self_ = nullptr;
  supervisor::Supervisor* supervisor_ = nullptr;
  uplink::UplinkPolicy* uplink_ = nullptr;
  net::Client* http_ = nullptr;
  update::Fetch* fetch_ = nullptr;
  net::TrustLoader* trust_ = nullptr;
  settings::Settings* settings_ = nullptr;
  update::UplinkCheck* server_ = nullptr;
  cycle::DutyCycle* duty_ = nullptr;
  cycle::WakeCycle* cycle_ = nullptr;
  MeshProbe* mesh_ = nullptr;
  UplinkProbe* agent_ = nullptr;
  AgentProbe* identity_ = nullptr;
  AgentLoopProbe* loop_ = nullptr;
  const net::SocketRotation* sockets_ = nullptr;
  cycle::NetworkClock* wall_ = nullptr;
  ModemTrace* trace_ = nullptr;
  HeapReport* heap_ = nullptr;
  health::CoreDump* dumps_ = nullptr;
  interfaces::Scratch* scratch_ = nullptr;
  update::ScannerSession* session_ = nullptr;
  bool driving_update_ = false;  // `rak update` is running the machine to its end
  bool ticked_ = false;          // the main loop has turned once: the trial's first condition
  // A command of this console is on the stack: `pump()` then reads the radio and leaves the
  // console alone, so that a blocking call inside a command cannot drive a transfer or a trial
  // from inside it (task p4-04).
  bool running_line_ = false;
  // Set while a report section is being written: where print() and printf() go instead of the
  // port, and nothing is kept in the ring while it is (task p13-01).
  interfaces::TextOut* report_ = nullptr;
  board::Slot slot_{};  // the slot the line being run is about
  // A member, not a local: it carries three page buffers (12 KB), more than the main task's stack
  // (CONFIG_ESP_MAIN_TASK_STACK_SIZE 3584) would hold; the console itself has static storage.
  flasher::Flasher flasher_;
  // The sequence of `rak provision` (task p5-03): ~11 KB of the base's reader, its window and
  // two run buffers, a member for the same reason.
  provision::Provision provision_;
  // §4a's reader, for `image verify base`. A member for the same reason: ~2 KB.
  image::BaseReader base_reader_;
  // The last few kilobytes this port printed, for `dump`. A member for the same reason the
  // flasher is one: 4 KB does not belong on the main task's 3584-byte stack.
  LogRing log_;
  // What `agent id` and `agent obs` are given (task p4-04): about seven hundred bytes and about
  // five hundred, members for the same reason - the main task's stack is 3584 bytes and the
  // console's own frames are on it too. Each is filled at the top of its own command and read
  // nowhere else.
  AgentIdentityView identity_view_;
  AgentObservationsView obs_view_;
  char line_[kMaxLineLength + 8] = {};
  std::size_t length_ = 0;
  bool last_was_cr_ = false;
  // While a secret's value is being typed the echo is asterisks (the agent firmware's
  // `secretValueIsBeingTyped`): the line so far begins `set <a secret key> `.
  bool secretBeingTyped() const;
};

}  // namespace console
}  // namespace core
