#include "core/console/commands.h"

namespace core {
namespace console {

const char* describe(Group group) {
  switch (group) {
    case Group::kUnit: return "the unit";
    case Group::kRadio: return "the radio";
    case Group::kImages: return "images, trust and this firmware's own slots";
    case Group::kUplink: return "the uplink";
    case Group::kDutyCycle: return "sleep and the battery";
    case Group::kJournal: return "the journal";
    case Group::kCount: break;
  }
  return "?";
}

const CommandDef kCommands[kCommandCount] = {
    // -- the unit ------------------------------------------------------------------------------
    {"help", "help", Group::kUnit, "the commands, one line each"},
    {"status", "status", Group::kUnit,
     "one screen: this firmware and what it is, why it booted, the radio and its clock, the "
     "battery as the radio last reported it, the images, the uplink's last attempt, the next wake"},
    {"get [key]", "get", Group::kUnit,
     "one setting, or every setting in the order of the table below; a secret prints set or "
     "unset and never its value, an unset key shows its fallback in brackets"},
    {"set <key> <value>", "set", Group::kUnit,
     "store a setting; the value is the rest of the line, trimmed, so a value with spaces is "
     "fine. It is validated before it is stored and takes effect as the table says"},
    {"erase confirm", "erase", Group::kUnit,
     "forget every setting and nothing else - the images, the journal, the bad list and the "
     "supervisor's counts stay. Without the word it refuses and says what the word is"},
    {"reboot", "reboot", Group::kUnit,
     "restart the Walter; the pins go to the safe state first and 'reboots' after it says it was "
     "asked for on the console"},
    {"reboots", "reboots", Group::kUnit,
     "why this board last restarted, and the four before that, with how long each run lasted"},
    {"heap", "heap", Group::kUnit,
     "the internal heap now: free, the largest free block, the least free since this boot, and "
     "how much of the main task's 16 KB stack has never been used. The block is the figure that "
     "decides whether an image starts at all. One line more says what the module's PSRAM is: its "
     "size and what is free of it, or that nothing has brought it up in this boot, or that none "
     "was found"},
    {"heap room", "heap room", Group::kUnit,
     "takes the room a step of a session lays a scanner's lines down in, exactly as a session "
     "takes it - the PSRAM brought up, 64 KB of it asked for, the whole of it written and read "
     "back - prints its room line and gives it straight back. A Walter with no radio proves its "
     "PSRAM with it"},
    {"coredump [erase confirm]", "coredump", Group::kUnit,
     "the core dump the panic handler left behind: whether there is one, whether its checksum "
     "holds, which of the two application slots wrote it, its panic line and its tasks. "
     "'coredump erase confirm' forgets it, and nothing else in this firmware ever does"},
    {"dump", "dump", Group::kUnit,
     "the last few kilobytes this port printed, oldest first, whole lines only. Nothing the "
     "radio sent as text is in it, and nothing the mesh said (S-12)"},

    // -- the radio -----------------------------------------------------------------------------
    {"pins", "pins", Group::kRadio,
     "the seven radio-facing pins, one line each: net, D-sub pin, GPIO, mode, level, use"},
    {"rak reset", "rak reset", Group::kRadio,
     "one 100 ms reset pulse on nRESET, open-drain, a second after the last one"},
    {"rak kill <seconds> [confirm]", "rak kill", Group::kRadio,
     "the radio's rail off for that long, then back: 1 to 30 whole seconds, and over 5 it wants "
     "the word 'confirm' - a repeater off the air is a decision, not a typo"},
    {"rak hello", "rak hello", Group::kRadio,
     "say hello to the radio: its version, role, slot and capabilities"},
    {"rak ping", "rak ping", Group::kRadio, "ping it, with the round trip"},
    {"rak status", "rak status", Group::kRadio,
     "its uptime, why it booted, its clock, its flags and counters"},
    {"rak id", "rak id", Group::kRadio, "its public key and advert name"},
    {"rak time [set <epoch>]", "rak time", Group::kRadio,
     "read its clock; 'rak time set <epoch>' sets it from here (a person at a console is the "
     "link protocol's third source of time)"},
    {"rak power", "rak power", Group::kRadio, "the three current-sense channels"},
    {"rak env", "rak env", Group::kRadio, "temperature, humidity, pressure"},
    {"rak cli <line>", "rak cli", Group::kRadio,
     "run one line on the radio's own console and print what it answered"},
    {"rak request <type> [hex data]", "rak request", Group::kRadio,
     "ask the radio's own request handler one question, as it answers an admin over the mesh and "
     "with nothing on the air: 01 status, 05 access list, 06 neighbours, 07 owner info. The "
     "answer is printed as hex, and a status also field by field"},
    {"rak scope", "rak scope", Group::kRadio,
     "the radio's default flood scope - the region every flood it sends for this unit goes out "
     "in - and what the next send would do with it. A read: nothing goes on the air"},
    {"rak events", "rak events", Group::kRadio, "the events the radio has sent"},
    {"rak text", "rak text", Group::kRadio,
     "the lines a scanner has sent instead of frames; they are printed and not logged (S-12)"},
    {"rak say <words>", "rak say", Group::kRadio,
     "say one line to a scanner - 'rak say sweep', 'rak say hist 869.4 869.8 25', 'rak say "
     "stop' - print its ack, then print whole every line of the next five seconds. Only to a "
     "scanner; printed and not logged (S-12)"},
    {"rak swd connect", "rak swd connect", Group::kRadio,
     "connect to the radio's debug port: DPIDR and the power-up, then the lines released"},
    {"rak swd id", "rak swd id", Group::kRadio,
     "identify the chip: part, variant, flash, protection, the core's state"},
    {"rak swd mem <addr> [words]", "rak swd mem", Group::kRadio,
     "read 1 to 32 words of the chip's memory, read-only; the address is hex 0x... or decimal "
     "and word-aligned"},
    {"rak flash-test confirm", "rak flash-test", Group::kRadio,
     "write, verify and erase a two-page pattern at the top of the radio's application region, "
     "only if those pages are blank; the radio restarts. It writes to the radio's flash outside "
     "the update machine, so it wants the word"},
    {"rak provision check", "rak provision check", Group::kRadio,
     "no write, ever: attach to the radio and say whether its access port is open (and its "
     "DEVICEID) or closed (and whether an application answers on the link), what the variant "
     "table would do, the base in the store, and the exact line to type next"},
    {"rak provision <DEVICEID>|locked|locked:<key16> confirm", "rak provision", Group::kRadio,
     "give a factory radio its base (S-5a): a chip erase through the CTRL-AP, the base's flash "
     "and UICR words through the one door, every word read back, one pin reset. It erases the "
     "radio whole - RUI3, any identity, UICR - so it wants the radio named and the word; the "
     "slot then awaits its first install (minutes; docs/provisioning.md)"},
    {"rak update", "rak update", Group::kRadio,
     "flash the candidate, prove it, make it golden - or roll back to the golden image and never "
     "try that candidate again (minutes; docs/update.md)"},
    {"rak update --first-install", "rak update --first-install", Group::kRadio,
     "the same with no golden image to return to: a person's command only"},
    {"rak update status", "rak update status", Group::kRadio,
     "the journal's story of the last update of the radio"},
    {"rak role scanner|repeater", "rak role", Group::kRadio,
     "flash the stored scanner image and prove a scanner is there; or the golden image back, "
     "proved as an update would be"},
    {"rak session [<seconds> <command>]", "rak session", Group::kRadio,
     "a whole session of one step: the scanner image, the command for that many seconds, then "
     "the golden image back and proved - about forty minutes, the radio off the mesh for all of "
     "it, every line printed whole and not logged (S-12). Without words it only says whether a "
     "session is open, since when, and what the next wake will do about it"},
    {"rak watch", "rak watch", Group::kRadio,
     "the supervisor's view: healthy since when, the last incidents, today's counts against the "
     "daily caps, a stop in force (docs/supervisor.md). It only reads"},
    {"rak watch reset-caps", "rak watch reset-caps", Group::kRadio,
     "empty the day's counts and lift a stop, journalled (the bench)"},
    {"rak ladder", "rak ladder", Group::kRadio,
     "climb the supervisor's ladder now - ask, reset, power-cycle, look at the chip, stop - each "
     "rung printed as it is tried (minutes: the waits are the real ones)"},
    {"rak mesh status <key>", "rak mesh status", Group::kRadio,
     "one status request to a neighbouring repeater over the mesh client: begin a job with its "
     "key, send, print the reply and the radio's client_tx before and after (the bench)"},

    // -- images, trust and this firmware's own slots --------------------------------------------
    {"image list", "image list", Group::kImages,
     "every slot's three images and its base: role, board, version, size, hash, when it was "
     "stored"},
    {"image verify <which>", "image verify", Group::kImages,
     "read one back out of flash and hold it to the SHA-256 in its record: what finds flash rot "
     "before an update does"},
    {"image erase <candidate|scanner|base>", "image erase", Group::kImages,
     "forget one; the golden image is never erased (S-5: a known-good image is always on hand)"},
    {"image bad", "image bad", Group::kImages,
     "the hashes of candidates that failed a health check and are never tried again"},
    {"image receive <which>", "image receive", Group::kImages,
     "hand this port to a framed transfer and take manifest.json, its .sig and the image - or, "
     "with `base`, the board's provision file (tools/walterctl.py push); the checks run here"},
    {"trust", "trust", Group::kImages,
     "the release keys this build accepts a manifest signed with, after a self-test of the "
     "signature arithmetic on this board"},
    {"trust tls", "trust tls", Group::kImages,
     "the TLS roots this build trusts - subject, fingerprint, expiry - and whether the modem's "
     "certificate slots hold them"},
    {"self status", "self status", Group::kImages,
     "this Walter's two application slots, the trial if one is running, and the last "
     "self-update's story from the journal"},
    {"self receive", "self receive", Group::kImages,
     "take a release of this firmware over this port into the other slot "
     "(tools/walterctl.py push --as self)"},
    {"self switch [radio-down]", "self switch", Group::kImages,
     "make the received image the next to boot, tell the radio, restart; it then has one boot to "
     "prove itself. 'radio-down' says the radio is known to be down"},
    {"self confirm", "self confirm", Group::kImages,
     "end the running image's trial early: valid (the bench)"},
    {"self reject", "self reject", Group::kImages,
     "end it early: rejected, on the bad list, restart into the old image (the bench)"},

    // -- the uplink ----------------------------------------------------------------------------
    {"lte", "lte", Group::kUplink,
     "the uplink: state, operator, band, signal, what the last attempt did and when the next one "
     "is allowed. It only reads - it does not start the modem"},
    {"lte up", "lte up", Group::kUplink,
     "bring the uplink up now, inside one wake's budget (minutes: an attach from cold is slow), "
     "whatever the backoff would have said"},
    {"lte down", "lte down", Group::kUplink, "the modem's radio off; the context goes with it"},
    {"lte time", "lte time", Group::kUplink,
     "the network's time, and whether it really is the network's"},
    {"lte id", "lte id", Group::kUplink,
     "the modem's IMEI and the SIM's ICCID and IMSI, for the label on the box: printed here, "
     "written nowhere else and in no other line"},
    {"http get <url>", "http get", Group::kUplink,
     "one GET over TLS whose chain is verified: the status, the headers worth naming, the first "
     "bytes as hex, the size, the time. https only; 'lte up' first"},
    {"fetch [base-url] [candidate|scanner|base]", "fetch", Group::kUplink,
     "a release from <base-url>/manifest.json into the candidate (default) or scanner image, or "
     "its provision file into the slot's base: the three steps, each of the six checks as it "
     "passes, the file in ranges (minutes). Without a base URL it uses the setting fetch.url"},
    {"trace", "trace", Group::kUplink,
     "whether the modem library's TX and RX lines are going to this port, what the trace is for, "
     "and how many lines it has printed"},
    {"trace modem on|off", "trace modem", Group::kUplink,
     "switch the library's own account of every AT command and every answer on, or off again - "
     "the bench's way to read a stall (docs/bench.md §13). It is not a setting: it ends at the "
     "next boot, and no secret reaches a trace line"},
    {"agent url", "agent url", Group::kUplink,
     "the server the agent's uplink is configured for (server.url), whether a token is set, and "
     "the X-Agent-Version header it sends"},
    {"agent probe", "agent probe", Group::kUplink,
     "one GET /agent/v1/config now, with the token: the status, Retry-After and the rate limit "
     "left, the config the server answered. The bench's first look at a server; 'lte up' first"},
    {"agent id", "agent id", Group::kUplink,
     "who this exit node says it is: the repeater's key, name and firmware from the link, the "
     "radio block its console agrees with, the job types the heartbeat advertises, and what this "
     "wake promises the server. Nothing of it is typed by a person"},
    {"agent heartbeat", "agent heartbeat", Group::kUplink,
     "the body POST /agent/v1/heartbeat would carry, as bytes, built and not sent: the bench's "
     "way to compare it with meshmaster.dk's contract fixture by eye"},
    {"agent obs [pull]", "agent obs", Group::kUplink,
     "the observation ring: how many adverts wait, how many were dropped, and the last five "
     "without their names. 'agent obs pull' drains the radio's own ring into it first"},
    {"agent wake", "agent wake", Group::kUplink,
     "one wake of the agent's loop now - the heartbeat, the offline buffer, the claim, the jobs, "
     "the observations - each step and the report printed. 'lte up' first; a job can be minutes"},
    {"agent jobs", "agent jobs", Group::kUplink,
     "the last ten jobs as the agent's library remembers them: id, type, outcome, transactions, "
     "whether the result reached the server"},
    {"agent state", "agent state", Group::kUplink,
     "the loop's saved state - the backoff, the accepted interval, the budget, a 401, the "
     "counters - and what the sleep keeps: whether it survived, and the kept image's store"},
    {"agent calls", "agent calls", Group::kUplink,
     "the last eight calls to the server that did not come back 2xx, newest first: which call, "
     "what came back or how far the uplink got, the wake's number and when. Kept across a sleep"},

    // -- sleep and the battery (task p3-04) ----------------------------------------------------
    {"wake", "wake", Group::kDutyCycle,
     "why this Walter is awake, the last ten wakes with their reasons and how long each lasted, "
     "the spurious count and whether the radio's line is armed as a wake source"},
    {"power", "power", Group::kDutyCycle,
     "the battery's band, the readings behind it, what a wake in that band may do and how long "
     "until the next one. Every threshold is a placeholder until the bench (docs/power.md)"},
    {"sleep now", "sleep now", Group::kDutyCycle,
     "go to sleep now for the interval the battery chose: the journal, SLEEP_NOTICE to the "
     "radio, the modem down, the pins safe and held, deep sleep. It does not come back - the "
     "next boot is the next wake"},
    {"sleep <seconds>", "sleep", Group::kDutyCycle,
     "the same, for a number of seconds a person picks: 1 to 604800. What the band allows is "
     "unchanged; only the timer is"},
    {"cycle now", "cycle now", Group::kDutyCycle,
     "run one whole wake on request: the ten steps of docs/cycle.md in order, each printed as it "
     "passes, and then sleep. It does not come back - the next boot is the next wake"},
    {"cycle dry", "cycle dry", Group::kDutyCycle,
     "what a wake would do, doing none of it: every step with its bound, its preconditions as "
     "they stand now, and what the backend seam is behind it. Nothing is sent and nothing is "
     "written"},
    {"stay [off]", "stay", Group::kDutyCycle,
     "keep the Walter awake without a cable, for the bench, bounded by twelve hours; 'stay off' "
     "ends it. Without it, and without a USB host, a wake that does not reach sleep in five "
     "minutes is ended by a reset"},
    {"stall [modem|main|all|unanswered|off]", "stall", Group::kDutyCycle,
     "the bench's fault on purpose, never for a unit in service: arm one stall for the next wake "
     "that runs with no USB host - a modem call that does not return, a main task that blocks, "
     "that and the second task stood down, or a modem call that is not answered - to see what "
     "ends it. Alone it says what is armed; a power cut takes it off"},

    // -- the journal ---------------------------------------------------------------------------
    {"journal", "journal", Group::kJournal,
     "the last entries in the flash journal in words, newest first, whatever wrote them: the "
     "radio's updates, this firmware's own, the supervisor's ladder"},
};

static_assert(sizeof kCommands / sizeof kCommands[0] == kCommandCount,
              "kCommandCount is the table's length");

}  // namespace console
}  // namespace core
