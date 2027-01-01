#pragma once

#include <functional>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

// SCHEDULED snapshots (GSA): what they are and what is valid.
//
// A dataset's schedule does not live in a file belonging to this program: it is made of USER
// PROPERTIES on the dataset itself, prefixed `org.zfsmgr:schedule-`. What runs them is a thread of
// the agent of that machine (`runGsaSchedulerThread` in `src/daemon/gsa.cpp`), every five
// minutes; the shell only reads and writes properties, and reads the scheduler's state.
//
// The decisions the scheduler takes —what to send, what to prune on each side, what the
// state of every schedule means— are pure functions here, with tests, and not buried in the
// daemon: see `planLevel`, `planPrune` and `summarize`.
//
// **Why this is in the base layer and not in the interface.** The rules lived inside
// `MainWindow::validatePendingGsaDrafts`, in Qt, and nowhere else. The moment the shell
// wanted to schedule anything —and it already can: `set org.zfsmgr:schedule-daily=7` works today—
// they would have to be rewritten, and there would be two copies drifting apart. This
// repository has already paid that bill three times: the ZFS property table, the transport
// reasons and the `zfs send` flags.
//
// There are no messages here: there are TYPED REASONS. Each interface words them as it must
// —the graphical one in its three languages, the shell in its own— and neither can invent a
// rule the other does not have.
//
// See docs/propuesta_gsa_cli.md.
namespace zfsmgr::base::gsa {

// The property prefix: `org.zfsmgr:schedule-enabled`, `-recursive`, `-hourly`… `-target`.
extern const char* const kPropertyPrefix;

// Every property a schedule is made of, full names. A levelling receives with
// `zfs recv -x` for each of them: a recursive levelling sends with `send -R`, which carries
// the dataset's properties, and the target ended up with a copy of the source's schedule
// —shown as a schedule of the target, though its daemon never runs received ones—
// (back/user/srvs on fc16, 2026-10-22).
const std::vector<std::string>& scheduleProperties();

struct Schedule {
    bool enabled{false};
    bool recursive{false};
    bool level{false};
    int hourly{0};
    int daily{0};
    int weekly{0};
    int monthly{0};
    int yearly{0};
    std::string target;   // «zfsm://connection/pool/dataset»
    // PULL: this dataset is a copy that THIS machine keeps by pulling from that one
    // («zfsm://connection/pool/dataset»), which must have its own schedule. No snapshots are
    // taken here; the retentions say how many of the pulled ones of each class to keep. Its
    // descendants with GSA snapshots come too, each into the same path under this one.
    std::string origin;

    bool hasNoRetentions() const {
        return hourly <= 0 && daily <= 0 && weekly <= 0 && monthly <= 0 && yearly <= 0;
    }
};

enum class Failure {
    None_,
    RetentionNotAnInteger,  // detail: the offending property
    EnabledWithNoRetention,
    LevelWithNoTarget,
    MalformedTarget,        // not the URL of a dataset
    TargetHasNoConnection,  // detail: the name of the missing connection
    ClashesWithRecursive,   // detail: the dataset that already has one
    MalformedOrigin,        // not the URL of a dataset
    OriginHasNoConnection,  // detail: the name of the missing connection
    OriginWithPush,         // a dataset that pulls does not also push (--to/--level)
    OriginRecursive,        // what is pulled follows the source's tree; no --recursive here
    ClashesWithPull,        // detail: the dataset that pulls, or the schedule inside it
};

struct Reason {
    Failure failure{Failure::None_};
    std::string dataset;   // who it happens to
    std::string detail;    // the property, the missing connection, or the other dataset
};

// Properties exactly as `zfs get` returns them → structure. Case-insensitive on the
// property name, as the interface was.
//
// It returns false only when a retention is not an integer >= 0; the remaining values cannot
// fail here (an unrecognised boolean is «off», which is the conservative reading).
bool fromProperties(const std::map<std::string, std::string>& props, Schedule& out,
                      Reason& why);

// Structure → the properties that have to be written, prefix included.
std::map<std::string, std::string> toProperties(const Schedule& p);

// One schedule, on its own. `connectionExists` is resolved by the caller: the list of
// connections belongs to the client, not to this layer.
bool isValid(const std::string& dataset, const Schedule& p,
            const std::function<bool(const std::string&)>& connectionExists, Reason& why);

// The set as a whole: two ENABLED schedules in the same pool cannot overlap when one of them
// is recursive. Checked apart because it is not a property of either one.
struct Entry {
    std::string dataset;
    Schedule schedule;
};
bool isValidSet(const std::vector<Entry>& fromTheSamePool, Reason& why);

// Where a source dataset of a pull lands: `origin` maps to `here`, and a descendant of it to
// the same path under `here`. Empty if `sourceDataset` is not `origin` nor below it.
std::string pullTargetFor(const std::string& origin, const std::string& sourceDataset,
                          const std::string& here);

// The agent's raw schedule properties («dataset<TAB>property<TAB>value[<TAB>source]», one line
// per property) grouped by dataset. Only those whose source is LOCAL, as the daemon's
// scheduler: an inherited schedule belongs to the parent, and showing it as the child's would
// make it look like there are two; a RECEIVED one came with a `send -R` and never runs.
std::map<std::string, std::map<std::string, std::string>> groupProperties(const std::string& raw);

// Is `dataset` the same as `ancestor`, or does it hang from it?
bool isSameOrDescendant(const std::string& dataset, const std::string& ancestor);

// The fallback Spanish wording of the reason, for whoever has no catalogue of their own.
std::string labelOf(Failure f);

// Which CLASS a snapshot belongs to, by its name: «hourly», «daily», «weekly», «monthly»,
// «yearly» —or whatever it says, since the classes are not a closed set—. Empty when the
// scheduler did not make it.
//
// The name is written by `gsaCreateSnapshot` as «GSA-<class>-<date>-<time>», so the class is
// whatever sits between the first and the second hyphen.
std::string snapshotClass(const std::string& name);

// A dataset's snapshots, ORDERED for display: first the manual ones, in the order they
// arrived, and then the scheduled ones grouped by class, with the known classes in order of
// period —from hourly to yearly— and the unknown ones last.
//
// Returns (class, snapshots) pairs; the empty class is the manual group, which always goes
// first and only when there is one. It lives here and not inside the tree because it is a
// RULE, not painting: the shell will want the same one when it lists snapshots.
std::vector<std::pair<std::string, std::vector<std::string>>> groupSnapshots(
    const std::vector<std::string>& names);

// ── The target ───────────────────────────────────────────────────────────────
//
// `zfsm://<connection>/<pool>/<dataset>`, written, stored in the property and read by the
// daemon the same way. A connection alone, a snapshot, a section or a pattern are
// `MalformedTarget`. `stored` is the URL normalised.
bool targetFromUrl(const std::string& text, std::string& stored, Reason& why);

// The two halves of a target, for whoever has to reach it. False if it is not the URL of a
// dataset.
bool splitTarget(const std::string& target, std::string& connection, std::string& dataset);

// The target as the machine that RUNS the schedule must read it. A client calls its own
// machine «local», and so does every other client about its own: written like that on a
// dataset of another machine, «local» would point at that machine. When the target is the
// client's Local connection and the schedule lives elsewhere, the connection is replaced by
// `clientHost`, the client machine's name, which is also how `peers --push` hands it over.
std::string targetForScheduleMachine(const std::string& target, bool targetIsClientLocal,
                                     bool scheduleOnClientLocal, const std::string& clientHost);

// ── Levelling: what to send and what to change on the target ─────────────────
//
// A snapshot of a dataset: its short name (after the «@») and its guid. The guid is what
// identifies it on both sides: `zfs send`/`recv` keep it and `zfs rename` does not change it,
// so the common base is found even after a snapshot was renamed on one side only.
struct SnapRef {
    std::string name;
    std::string guid;
    // The transaction group it was taken in: the order between snapshots and bookmarks of one
    // dataset. 0 when the listing did not bring it.
    unsigned long long txg{0};
};

struct LevelPlan {
    enum class Kind {
        Full,         // the target does not exist: everything is sent
        Incremental,  // `send -I @base` up to the newest of the source
        UpToDate,     // the target already has the newest of the source
        Conflict,     // sending would destroy something on the target: nothing is sent
        // The newest point both share is a snapshot the source only keeps as a BOOKMARK:
        // `send -i #base` up to `bridge`, the first source snapshot after it, and then, if
        // there are more, `send -I @bridge` up to the newest. So none in between is lost.
        IncrementalFromBookmark,
    };
    Kind kind{Kind::Full};
    std::string base;    // source name of the newest common snapshot (empty: none is shared);
                         // with IncrementalFromBookmark, the name of the source bookmark
    std::string bridge;  // IncrementalFromBookmark: the first source snapshot after `base`
    // Common snapshots whose name differs: (name on the target, name it must take).
    std::vector<std::pair<std::string, std::string>> renameOnTarget;
    // GSA snapshots of the target, older than the base, that the source no longer has.
    std::vector<std::string> pruneOnTarget;
    // Why it is a conflict: the target snapshots that `recv -F` would destroy, or empty when
    // the target exists and shares nothing with the source.
    std::vector<std::string> conflicting;
};

// Both lists oldest first, as `zfs list -s creation` gives them. `targetExists` tells «no
// snapshots» from «no dataset». Only `GSA-` snapshots are ever pruned on the target, and
// never the base.
//
// `sourceBookmarks` (names without the «#») are a base only where no snapshot is: a bookmark
// keeps a snapshot's guid after the snapshot is destroyed, so the target's copy of it still
// matches. Not for a replication stream (`send -R`), which needs a snapshot to start from:
// whoever levels recursively leaves them out.
LevelPlan planLevel(const std::vector<SnapRef>& source, const std::vector<SnapRef>& target,
                    bool targetExists, const std::vector<SnapRef>& sourceBookmarks = {});

// What is left to prune on the target AFTER the send. A recursive levelling sends with
// `send -R` and receives with `recv -F`, and with a replication stream `recv -F` itself
// destroys the target snapshots the source no longer has: the planned prune then failed on
// «could not find any snapshots to destroy» and the schedule went red although the target
// was exactly as it should be (2026-10-20, the first daily of `srvs` past its retention).
// `present` is what the target has after receiving; the ones no longer there are gone.
std::vector<std::string> stillToPrune(const std::vector<std::string>& planned,
                                      const std::vector<std::string>& present);

// The «name\tguid» lines of `zfs list -t snapshot -o name,guid -d 1 <dataset>` as SnapRefs,
// in the order given. Lines of other datasets are skipped.
// A third column, when there is one, is the createtxg.
std::vector<SnapRef> parseSnapRefs(const std::string& zfsList, const std::string& dataset);

// The same for bookmarks: «name\tguid\tcreatetxg…» lines of `zfs list -t bookmark`, names
// without the «#». Lines of other datasets are skipped.
std::vector<SnapRef> parseBookmarkRefs(const std::string& zfsList, const std::string& dataset);

// ── Pruning one class ────────────────────────────────────────────────────────

struct PrunePlan {
    std::vector<std::string> destroy;   // short names, oldest first
    bool keptBase{false};   // the protected snapshot was beyond the retention and was kept
    // Every protected snapshot that was beyond the retention and was kept, oldest first.
    std::vector<std::string> kept;
};

// The `GSA-<klass>-<stamp>` among `names` (short names) beyond the newest `keep`, ordered by
// the stamp in the NAME, not by `creation`. `protectedName` —the base of the levelling— is
// never destroyed: with the target down for longer than the retention, destroying it would
// break the incremental chain for good.
PrunePlan planPrune(const std::vector<std::string>& names, const std::string& klass, int keep,
                    const std::string& protectedName);
// The same with SEVERAL protected snapshots: the base of this machine's own levelling and
// every snapshot another machine holds as the base of the copy it pulls (see
// heldByPullers). None of them is destroyed, whatever the retention.
PrunePlan planPrune(const std::vector<std::string>& names, const std::string& klass, int keep,
                    const std::set<std::string>& protectedNames);

// The tag of a `zfs hold` a pulling machine puts on the source's snapshot it uses as its base:
// «zfsmgr-pull:<its uid>:<its dataset>». One per pulling dataset, so each one's base survives
// the source's retention while that machine is down, and they do not get in each other's way.
extern const char* const kPullHoldPrefix;

// The BOOKMARK a pulling machine keeps on the source at the base of its copy, in place of a
// hold: the source prunes freely and the next pull still goes, from the bookmark. Its name is
// the tag with the dataset's «/» as «:», as a bookmark name takes no «/».
std::string pullBookmarkName(const std::string& machineUid, const std::string& localDataset);
// Back: the tag «zfsmgr-pull:<uid>:<dataset>» of such a bookmark name (without the «#»), or
// empty if it is not one.
std::string pullTagOfBookmark(const std::string& bookmarkName);

// The bookmark a PUSHING schedule keeps on its own dataset at the last levelled snapshot, so
// the source's prune no longer has to keep that snapshot: «zfsmgr-level:<connection>:<dataset
// with «/» as «:»>» of the target. Empty if `target` is not a dataset URL. Anything a bookmark
// name does not take becomes «_».
std::string levelBookmarkName(const std::string& target);

// The short names of the snapshots of `dataset` held by a pulling machine, from the output of
// `zfs holds -H <snapshots>` («dataset@snap<TAB>tag<TAB>time», one line per hold). With
// `recursive`, a hold on a descendant's snapshot of the same name counts too: `zfs destroy -r
// dataset@snap` would fail on it, and renaming it would leave that machine without its base.
std::set<std::string> heldByPullers(const std::string& zfsHolds, const std::string& dataset,
                                    bool recursive);

// The newest `GSA-<klass>-…` among `names`, by the stamp in the name. Empty if there is none.
std::string newestOfClass(const std::vector<std::string>& names, const std::string& klass);

// ── Whether to level now ─────────────────────────────────────────────────────
//
// The levelling runs as a JOB of the daemon, apart from the pass: the pass takes the
// snapshots and prunes, and this decides whether a levelling job has to be launched.
struct LevelTrigger {
    bool levelOn{false};
    bool jobActive{false};          // a levelling job for this dataset is queued or running
    bool newSnapshot{false};        // this pass took or renamed a snapshot
    bool prunedSource{false};       // this pass destroyed snapshots at the source
    bool forced{false};             // `schedule run`
    bool hasPrevious{false};        // there has been a levelling before
    bool previousOk{false};
    bool previousCancelled{false};  // the previous one was cancelled by the user
};

enum class LevelAction {
    Nothing,
    Wait,    // one is already queued or running: never two for the same dataset
    Start,
};

// - Never a second job for the same dataset.
// - A new snapshot, a pruned source (the target is pruned at the same time), the first time
//   or `schedule run`: start.
// - A failed one is retried in the next pass, without waiting for the next period.
// - A CANCELLED one is not: the user stopped it, and restarting it five minutes later would
//   make cancelling pointless. It waits for a new snapshot or `schedule run`.
LevelAction decideLevel(const LevelTrigger& t);

// ── State of the schedules, as the daemon reports it (`--dump-gsa-status`) ───

struct DatasetState {
    std::string dataset;
    std::string destination;  // stored form; empty if it does not level. For a pull, the ORIGIN
    bool level{false};
    bool pull{false};          // this dataset pulls from `destination` (schedule-origin)
    bool pending{false};       // scheduled, but no pass has looked at it yet
    long long lastEval{0};
    std::string lastSnapshot;
    long long lastSnapshotTime{0};
    long long lastLevelTime{0};
    bool levelOk{true};
    bool hasLevel{false};      // there has been at least one levelling
    // The first thing that went wrong, in this order: levelling, snapshot, pruning,
    // pruning of the target. Empty when everything is green.
    std::string failedStep;    // «level», «snapshot», «prune», «target-prune»
    std::string error;
    long long errorTime{0};
    bool levelCancelled{false};   // the last levelling was cancelled by the user
    // The levelling job in progress, if there is one. Being in progress is not an error.
    std::string levelJob;         // its id
    std::string levelJobState;    // «queued» or «running»
    unsigned long long levelJobBytes{0};
    long long next{0};  // when its next snapshot is due (daemon's clock); 0 unknown
};

struct ConnectionState {
    std::string connection;
    bool checked{false};
    std::string whyNotChecked;
    bool stale{false};         // there are schedules and the scheduler has not passed lately
    long long lastPass{0};
    long long now{0};          // the daemon's clock when it answered
    std::vector<DatasetState> datasets;
};

// When the period of `klass` («hourly» … «yearly») after the one holding `now` starts, in
// the local time of whoever calls it: the daemon, whose clock decides the periods. Weeks are
// ISO weeks (they start on Monday), as in the snapshot names.
long long nextPeriodStart(const std::string& klass, long long now);

// The schedule due soonest among `states`, for one line: its connection and dataset in
// `connection`/`dataset`. 0 if none says when.
long long soonestNext(const std::vector<ConnectionState>& states, std::string& connection,
                      std::string& dataset);

// The daemon's JSON → structure. `stale` is decided here, with the daemon's own clock, so a
// skewed client clock cannot make it lie: more than `staleAfterSecs` since the last pass with
// schedules enabled.
bool parseState(const std::string& json, ConnectionState& out, std::string& error,
                long long staleAfterSecs = 900);

enum class Verdict { NoSchedules, AllGreen, WithErrors };

// What the CLI says when it starts. `bad` gets the datasets in red; `unchecked`, the
// connections that could not be asked. A stale scheduler counts as an error of every
// dataset of that connection.
Verdict summarize(const std::vector<ConnectionState>& all,
                  std::vector<std::pair<std::string, DatasetState>>& bad,
                  std::vector<const ConnectionState*>& unchecked);

// How many levellings are queued or running among `all`: the start-up line mentions them.
int levellingsInProgress(const std::vector<ConnectionState>& all);

}  // namespace zfsmgr::base::gsa
