// PS5 Themes app - the one thread that talks to the plugin.
// SPDX-License-Identifier: GPL-3.0-or-later

#include "themes/link.hpp"

#include "themes/json.hpp"

#include <utility>

#include <algorithm>
#include <chrono>

namespace themes
{
namespace
{

constexpr std::size_t kMostStatus = 4u << 20; // a status lists every theme
constexpr std::size_t kMostReply = 64u << 10;
constexpr std::size_t kMostLog = 256u << 10;  // the plugin sends its last 64 KiB
constexpr int kStatusTimeoutMs = 10000;       // it walks every theme's folder, as the web manager allows
constexpr int kApplyTimeoutMs = 5000;
constexpr int kActionTimeoutMs = 8000;
constexpr int kStorageTimeoutMs = 30000; // sizes every folder it keeps
constexpr int kAwaitPolls = 12;
constexpr int kSilentPolls = 3;          // unanswered status polls before the plugin is started (about 3 s)
constexpr std::int64_t kStartWaitMs = 60000; // for a started plugin to answer
constexpr int kMostLaunches = 2;              // by the app itself while it is open
constexpr std::size_t kMostEntries = 200;
// How old a page on screen may get before it is read again, by Page.
constexpr std::int64_t kFreshMs[6] = {0, 5000, 5000, 15000, 3000, 1000};
constexpr const char *kPaths[6] = {"", "/api/settings", "/api/access", "/api/storage", "/api/log", "/api/software"};

const char *const kNoAnswer = "PS5 Themes didn't answer. Is it still running?";

} // namespace

std::int64_t now_ms()
{
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

Link::Link(int port) : port_(port)
{
    view_.activity = std::make_shared<const std::vector<Entry>>();
}

Link::~Link()
{
    {
        std::lock_guard guard(lock_);
        stop_ = true;
    }
    wake_.notify_all();
    if (running_)
        pthread_join(thread_, nullptr);
}

bool Link::start()
{
    pthread_attr_t attributes;
    pthread_attr_init(&attributes);
    pthread_attr_setstacksize(&attributes, 256u << 10); // console threads get a small stack unless asked
    running_ = pthread_create(&thread_, &attributes, run, this) == 0;
    pthread_attr_destroy(&attributes);
    return running_;
}

Link::View Link::view() const
{
    std::lock_guard guard(lock_);
    return view_;
}

std::size_t Link::add_entry(Entry entry)
{
    auto list = std::make_shared<std::vector<Entry>>(*view_.activity);
    if (list->size() >= kMostEntries)
    {
        list->erase(list->begin());
        ++dropped_;
    }
    list->push_back(std::move(entry));
    view_.activity = std::move(list);
    if (on_done && !view_.activity->back().pending)
        on_done(view_.activity->back());
    return dropped_ + view_.activity->size() - 1;
}

template <typename F> void Link::change_entry(std::size_t index, F &&change)
{
    if (index < dropped_ || index - dropped_ >= view_.activity->size())
        return;
    auto list = std::make_shared<std::vector<Entry>>(*view_.activity);
    Entry &entry = (*list)[index - dropped_];
    change(entry);
    if (on_done && !entry.pending)
        on_done(entry);
    view_.activity = std::move(list);
}

bool Link::apply(const std::string &id, const std::string &name)
{
    {
        std::lock_guard guard(lock_);
        if (pending_ || view_.applying || view_.reach != Reach::ready)
            return false;
        pending_ = id;
        pending_name_ = name;
        apply_id_ = id;
        view_.applying = true;
        apply_start_ms_ = now_ms();
        apply_entry_ = add_entry({apply_start_ms_, "Applying " + name, {}, -1, true, false});
        apply_open_ = true;
    }
    wake_.notify_all();
    return true;
}

void Link::queue(const char *method, std::string path, Page refresh, std::string title)
{
    const std::int64_t start = now_ms();
    const std::size_t entry = add_entry({start, std::move(title), {}, -1, true, false});
    jobs_.push_back({method, std::move(path), refresh, entry, start});
    view_.busy = true;
}

void Link::set_setting(const std::string &name, bool on, std::string title)
{
    {
        std::lock_guard guard(lock_);
        if (view_.settings)
        {
            auto shown = std::make_shared<Settings>(*view_.settings);
            for (auto &[key, value] : shown->values)
                if (key == name)
                    value = on;
            view_.settings = std::move(shown);
        }
        queue("POST", "/api/settings?name=" + query_value(name) + "&on=" + (on ? "1" : "0"), Page::settings,
              std::move(title));
    }
    wake_.notify_all();
}

void Link::set_access(const std::string &mode, std::string title)
{
    {
        std::lock_guard guard(lock_);
        if (view_.access)
        {
            auto shown = std::make_shared<Access>(*view_.access);
            shown->mode = mode;
            view_.access = std::move(shown);
        }
        queue("POST", "/api/access?mode=" + query_value(mode), Page::access, std::move(title));
    }
    wake_.notify_all();
}

void Link::forget_device(const std::string &id, std::string title)
{
    {
        std::lock_guard guard(lock_);
        if (view_.access)
        {
            auto shown = std::make_shared<Access>(*view_.access);
            std::erase_if(shown->devices, [&](const Device &d) { return d.id == id; });
            view_.access = std::move(shown);
        }
        queue("DELETE", "/api/access/devices?id=" + query_value(id), Page::access, std::move(title));
    }
    wake_.notify_all();
}

void Link::clean_storage(std::string title)
{
    {
        std::lock_guard guard(lock_);
        queue("POST", "/api/storage/clean?what=firmware", Page::storage, std::move(title));
    }
    wake_.notify_all();
}

void Link::check_software(std::string title)
{
    {
        std::lock_guard guard(lock_);
        queue("POST", "/api/software/check", Page::software, std::move(title));
    }
    wake_.notify_all();
}

void Link::install_software(std::string title)
{
    {
        std::lock_guard guard(lock_);
        queue("POST", "/api/software/install?app=" + query_value(app_version), Page::software, std::move(title));
    }
    wake_.notify_all();
}

void Link::note(std::string title, std::string detail, bool failed)
{
    std::lock_guard guard(lock_);
    add_entry({now_ms(), std::move(title), std::move(detail), -1, false, failed});
}

void Link::want(Page page)
{
    {
        std::lock_guard guard(lock_);
        if (wanted_ == page)
            return;
        wanted_ = page;
    }
    wake_.notify_all();
}

void *Link::run(void *self)
{
    static_cast<Link *>(self)->loop();
    return nullptr;
}

void Link::loop()
{
    for (;;)
    {
        std::optional<std::string> apply;
        std::optional<Job> job;
        {
            std::lock_guard guard(lock_);
            if (stop_)
                return;
            apply.swap(pending_);
            if (!apply && !jobs_.empty())
            {
                job = std::move(jobs_.front());
                jobs_.pop_front();
            }
        }
        if (apply)
            send_apply(*apply);
        else if (job)
            send(*job);
        poll();
        bool launch_now = false;
        {
            std::lock_guard guard(lock_);
            launch_now = std::exchange(launch_due_, false);
        }
        if (launch_now)
            launch();

        // Once the plugin answers: it looks for an update by itself (at most once a day, when its "updates"
        // setting is on), and the app reads what it found while it looks.
        bool auto_check = false;
        {
            std::lock_guard guard(lock_);
            if (view_.reach == Reach::ready && !auto_checked_)
                auto_checked_ = auto_check = true;
        }
        if (auto_check)
        {
            ask("POST", "/api/software/check?auto=1", kMostReply, kActionTimeoutMs, port_);
            std::lock_guard guard(lock_);
            software_reads_ = 30;
        }

        Page page = Page::none;
        {
            std::lock_guard guard(lock_);
            const auto at = static_cast<std::size_t>(wanted_);
            if (wanted_ != Page::none && !view_.applying && jobs_.empty() && now_ms() - read_ms_[at] >= kFreshMs[at])
                page = wanted_;
        }
        if (page != Page::none)
            fetch(page);
        bool look = false;
        {
            std::lock_guard guard(lock_);
            const auto at = static_cast<std::size_t>(Page::software);
            if (software_reads_ > 0 && page != Page::software && now_ms() - read_ms_[at] >= kFreshMs[at])
                look = true, --software_reads_;
        }
        if (look)
            fetch(Page::software);

        std::unique_lock guard(lock_);
        view_.busy = !jobs_.empty();
        if (!jobs_.empty() || pending_)
            continue;
        const auto wait = view_.applying                     ? std::chrono::milliseconds(400)
                          : view_.start == Start::starting ? std::chrono::milliseconds(1000)
                                                           : std::chrono::milliseconds(1500);
        const Page seen = wanted_;
        wake_.wait_for(guard, wait, [&]
                       { return stop_ || pending_.has_value() || !jobs_.empty() || wanted_ != seen || launch_due_; });
    }
}

void Link::send_apply(const std::string &id)
{
    const auto reply = ask("POST", "/api/apply?id=" + query_value(id), kMostReply, kApplyTimeoutMs, port_);
    std::lock_guard guard(lock_);
    if (reply && reply->status == 200)
    {
        awaiting_ = id;
        awaiting_result_ = view_.snapshot ? view_.snapshot->result : std::string();
        awaiting_applied_ = view_.snapshot ? view_.snapshot->applied : std::string();
        awaiting_polls_ = 0;
        apply_seen_ = false;
        return;
    }
    view_.applying = false;
    view_.notice = reply ? error_text(reply->body, "PS5 Themes couldn't apply that theme.") : kNoAnswer;
    view_.notice_trouble = true;
    ++view_.notice_id;
    apply_open_ = false;
    const int took = static_cast<int>(now_ms() - apply_start_ms_);
    change_entry(apply_entry_, [&](Entry &e) {
        e.title = pending_name_ + " was not applied";
        e.detail = view_.notice;
        e.took_ms = took;
        e.pending = false;
        e.failed = true;
    });
}

void Link::send(const Job &job)
{
    const bool storage = job.refresh == Page::storage;
    const auto reply =
        ask(job.method, job.path, kMostReply, storage ? kStorageTimeoutMs : kActionTimeoutMs, port_);
    std::string detail;
    const bool done = reply && reply->status == 200;
    if (done && storage)
    {
        const auto root = json::parse(reply->body);
        const long long freed = root ? root->integer("freed", 0) : 0;
        detail = freed > 0 ? "Freed " + size_text(freed) + "." : "Nothing was removed.";
        if (root && root->integer("kept", 0) > 0)
            detail += " Some copies are in use and stay until the console restarts.";
    }
    else if (!done)
        detail = reply ? error_text(reply->body, "PS5 Themes refused it.") : kNoAnswer;
    {
        std::lock_guard guard(lock_);
        const int took = static_cast<int>(now_ms() - job.start_ms);
        change_entry(job.entry, [&](Entry &e) {
            e.detail = detail;
            e.took_ms = took;
            e.pending = false;
            e.failed = !done;
        });
        if (!done || storage) // (what was freed is said too)
        {
            view_.notice = detail;
            view_.notice_trouble = !done;
            ++view_.notice_id;
        }
    }
    fetch(job.refresh); // what is true now, whatever was shown
}

void Link::fetch(Page page)
{
    const auto at = static_cast<std::size_t>(page);
    const bool log = page == Page::log;
    const std::string path = page == Page::software ? std::string(kPaths[at]) + "?app=" + query_value(app_version)
                                                    : std::string(kPaths[at]);
    const auto reply = ask("GET", path, log ? kMostLog : kMostReply,
                           page == Page::storage ? kStorageTimeoutMs : kActionTimeoutMs, port_);
    const bool ok = reply && reply->status == 200;
    std::lock_guard guard(lock_);
    read_ms_[at] = now_ms();
    // A change still queued for this page is already shown; its own read follows it. Taking this one would put
    // the old state back on screen until then.
    if (std::any_of(jobs_.begin(), jobs_.end(), [&](const Job &j) { return j.refresh == page; }))
        return;
    bool read = false;
    if (ok && page == Page::settings)
        if (auto s = parse_settings(reply->body))
            view_.settings = std::make_shared<const Settings>(std::move(*s)), read = true;
    if (ok && page == Page::access)
        if (auto a = parse_access(reply->body))
            view_.access = std::make_shared<const Access>(std::move(*a)), read = true;
    if (ok && page == Page::storage)
        if (auto s = parse_storage(reply->body))
            view_.storage = std::make_shared<const Storage>(std::move(*s)), read = true;
    if (ok && log)
        view_.log = std::make_shared<const std::string>(std::move(reply->body)), read = true;
    if (ok && page == Page::software)
        if (auto s = parse_software(reply->body))
        {
            if (!s->busy && s->state != "checking")
                software_reads_ = 0; // (it has finished looking)
            view_.software = std::make_shared<const Software>(std::move(*s)), read = true;
        }
    if (read && view_.trouble == page)
        view_.trouble = Page::none;
    else if (!read)
        view_.trouble = page;
}

void Link::start_now()
{
    {
        std::lock_guard guard(lock_);
        if (!start_plugin || view_.start == Start::starting)
            return;
        launch_due_ = true;
    }
    wake_.notify_all();
}

void Link::launch()
{
    {
        std::lock_guard guard(lock_);
        view_.start = Start::starting;
        view_.start_problem.clear();
        ++launches_;
        start_ms_ = now_ms();
        start_entry_ = add_entry({start_ms_, "Starting PS5 Themes", "", -1, true, false});
    }
    const Launch result = start_plugin(); // (reads and sends a 1.6 MB copy: not under the lock)
    std::lock_guard guard(lock_);
    if (result.sent)
        return;
    view_.start = Start::failed;
    view_.start_problem = result.problem;
    change_entry(start_entry_, [&](Entry &e) {
        e.title = "PS5 Themes couldn't be started";
        e.detail = result.problem;
        e.took_ms = static_cast<int>(now_ms() - start_ms_);
        e.pending = false;
        e.failed = true;
    });
}

void Link::poll()
{
    const auto reply = ask("GET", "/api/status", kMostStatus, kStatusTimeoutMs, port_);
    std::optional<Snapshot> status = reply && reply->status == 200 ? parse_status(reply->body) : std::nullopt;

    std::lock_guard guard(lock_);
    if (reply && reply->status == 503)
        return; // all its workers busy: it is there; ask again next time
    const Reach before = view_.reach;
    if (view_.start == Start::starting && now_ms() - start_ms_ > kStartWaitMs)
    {
        view_.start = Start::failed;
        view_.start_problem = view_.reach == Reach::too_old
                                  ? "The newer PS5 Themes was handed to the payload loader, but the older one is "
                                    "still the one answering. Restart the console, then open this app again."
                                  : "It was handed to the payload loader, but hasn't answered in a minute. Try "
                                    "again, or start it from etaHEN or Payload Manager.";
        change_entry(start_entry_, [&](Entry &e) {
            e.title = "PS5 Themes didn't start";
            e.detail = view_.start_problem;
            e.took_ms = static_cast<int>(now_ms() - start_ms_);
            e.pending = false;
            e.failed = true;
        });
    }
    if (!status)
    {
        view_.reach = Reach::unreachable;
        if (answered_ && view_.start == Start::idle && start_plugin && ++silent_ >= kSilentPolls)
            view_.start = Start::stopped;
        else if (!answered_ && start_plugin && view_.start == Start::idle && ++silent_ >= kSilentPolls &&
                 launches_ < kMostLaunches)
            launch_due_ = true;
        else if (!answered_ && view_.start == Start::idle && silent_ >= kSilentPolls && start_plugin)
        {
            view_.start = Start::failed; // started twice already: the player decides
            view_.start_problem = "It stopped again after this app started it. Settings, Log in the web manager "
                                  "says why, once it runs. Try again, or start it from etaHEN or Payload Manager.";
        }
        if (!pending_)
            view_.applying = false;
        awaiting_.reset();
        if (before != Reach::unreachable)
            add_entry({now_ms(), before == Reach::checking ? "PS5 Themes isn't running" : "PS5 Themes stopped answering",
                       "Nothing answers on this console at 127.0.0.1:" + std::to_string(port_) + ".", -1, false, true});
        if (apply_open_ && !pending_)
        {
            apply_open_ = false;
            const int took = static_cast<int>(now_ms() - apply_start_ms_);
            change_entry(apply_entry_, [&](Entry &e) {
                e.title = pending_name_ + ": no result";
                e.detail = "PS5 Themes stopped answering before it said how the apply went.";
                e.took_ms = took;
                e.pending = false;
                e.failed = true;
            });
            view_.notice = pending_name_ + ": PS5 Themes stopped answering before it said how the apply went.";
            view_.notice_trouble = true;
            ++view_.notice_id;
        }
        return;
    }
    auto snapshot = std::make_shared<const Snapshot>(std::move(*status));
    view_.reach = version_number(snapshot->version) >= kMinPluginVersion ? Reach::ready : Reach::too_old;
    silent_ = 0;
    answered_ = true;
    if ((view_.start == Start::failed || view_.start == Start::stopped) && view_.reach == Reach::ready)
        view_.start = Start::idle; // started some other way, or back by itself
    if (view_.start == Start::starting && view_.reach == Reach::ready)
    {
        view_.start = Start::idle;
        const int took = static_cast<int>(now_ms() - start_ms_);
        change_entry(start_entry_, [&](Entry &e) {
            e.title = "Started PS5 Themes " + snapshot->version;
            e.detail = "This app handed its copy to the console's payload loader.";
            e.took_ms = took;
            e.pending = false;
        });
    }
    if (view_.reach != before)
        add_entry({now_ms(),
                   view_.reach == Reach::ready ? "Connected to PS5 Themes " + snapshot->version
                                               : "PS5 Themes " + snapshot->version + " is too old for this app",
                   view_.reach == Reach::ready ? "On this console, at 127.0.0.1. No network is needed."
                                               : "This app needs PS5 Themes 2.01 or newer.",
                   -1, false, view_.reach != Reach::ready});
    const bool under_way = !snapshot->applying.empty() || snapshot->percent >= 0;
    // Applying the theme that is on already changes nothing but the result, so only a change counts.
    const bool moved = snapshot->result != awaiting_result_ || snapshot->applied != awaiting_applied_;
    apply_seen_ = apply_seen_ || (apply_open_ && under_way);
    if (awaiting_ && (under_way || moved || ++awaiting_polls_ >= kAwaitPolls))
        awaiting_.reset();
    view_.applying = pending_.has_value() || awaiting_.has_value() || under_way;
    if (apply_open_ && !view_.applying)
    {
        apply_open_ = false;
        const int took = static_cast<int>(now_ms() - apply_start_ms_);
        const std::string &result = snapshot->result;
        const std::string first = first_sentence(result);
        const bool reported = (apply_seen_ || moved) && !result.empty();
        // Whether it is on the console now, from the status itself rather than the result's wording.
        const bool failed = !reported || snapshot->applied != (apply_id_ == "none" ? std::string() : apply_id_);
        if (failed) // all of the reason, not its first sentence
        {
            view_.notice = reported ? result : pending_name_ + ": PS5 Themes didn't report on it. Settings, Log says what it did.";
            view_.notice_trouble = true;
            ++view_.notice_id;
        }
        change_entry(apply_entry_, [&](Entry &e) {
            e.title = reported ? first : pending_name_ + ": PS5 Themes didn't report on it";
            e.detail = !reported ? "It took the request, but its last result didn't change. Settings, Log says "
                                   "what it did."
                       : after_first_sentence(result);
            e.took_ms = took;
            e.pending = false;
            e.failed = failed;
        });
    }
    view_.snapshot = std::move(snapshot);
}

} // namespace themes
