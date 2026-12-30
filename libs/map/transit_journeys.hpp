#pragma once

#include "map/transit_networks_manager.hpp"

#include "timetable/date.hpp"
#include "timetable/journey.hpp"
#include "timetable/journey_check.hpp"
#include "timetable/journey_planner.hpp"
#include "timetable/local_time.hpp"
#include "timetable/realtime_matcher.hpp"
#include "timetable/stop_board.hpp"
#include "timetable/stop_links.hpp"

#include "routing/routing_callbacks.hpp"

#include "geometry/latlon.hpp"

#include "base/cancellable.hpp"
#include "base/thread_checker.hpp"
#include "base/thread_pool_delayed.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// The journeys offered between the points of the user, kept up to date with the time, the networks and the real-time
// feeds while the panel that shows them is open. Every public method belongs to the gui thread; the searches run on a
// thread of their own, one at a time.
class TransitJourneys
{
public:
  enum class Status : uint8_t
  {
    Idle,
    // What the user asked for last is not there yet. The journeys of the previous question may still be shown.
    Searching,
    Ready,
    NoTimetable,
    NoJourney,
    MissingMaps
  };

  struct Env
  {
    std::function<int64_t()> m_nowUtc;
    // Runs |task| on the gui thread after |delaySec|.
    std::function<void(uint32_t delaySec, std::function<void()> task)> m_runLater;
    // Called on the search thread.
    timetable::UtcOffsetFn m_offset;
    // Called on the search thread, for each search: it goes away with what it has loaded at the end.
    std::function<std::unique_ptr<timetable::WalkRouter>()> m_makeWalkRouter;
    // Empty outside of all maps.
    std::function<std::string(ms::LatLon const &)> m_mapAt;
    std::function<bool(std::string const & map)> m_hasMap;
  };

  struct Shown
  {
    timetable::Journey m_journey;
    timetable::JourneyBreak m_break = timetable::JourneyBreak::None;
    std::vector<timetable::BoardAlert> m_alerts;
    int64_t m_checkedUtc = 0;
  };

  struct View
  {
    // Ready while there is a journey that the user selected.
    Status m_status = Status::Idle;
    // What became of the last search, whatever the user selected: neither its own question nor Searching. Idle until
    // there is an answer.
    Status m_found = Status::Idle;
    timetable::JourneyTime m_time = {timetable::JourneyTime::Kind::DepartAt, 0};
    // m_time follows the clock.
    bool m_now = true;
    // Sorted by departure.
    std::vector<Shown> m_journeys;
    size_t m_selected = 0;
    // Else the first one is, for want of a choice.
    bool m_isSelectedByUser = false;
    std::optional<timetable::WalkRouter::Path> m_walkOnly;
    // Whether ShowNext() has something to start from. Not told by m_journeys, which may hold the selected one alone.
    bool m_hasNext = false;
    std::vector<timetable::ExpiredNetwork> m_expired;
    // When m_found says so.
    std::vector<std::string> m_missingMaps;
    std::vector<std::string> m_mapsWithSuggestions;
    // See SetUntoldResult().
    Status m_untoldResult = Status::Idle;
    // As in TransitNetworksManager::Board, for the networks of m_journeys.
    bool m_manualRefresh = false;
    int64_t m_realtimeAtUtc = 0;
    // Index space of JourneyRide::m_network.
    std::vector<TransitNetworksManager::JourneyNetwork> m_networks;
    // When the last of the installed networks ends.
    std::optional<timetable::Date> m_lastDay;
  };

  // |networks| must outlive the object.
  TransitJourneys(TransitNetworksManager & networks, Env env);
  // Interrupts the search in progress and waits for its end.
  ~TransitJourneys();

  TransitJourneys(TransitJourneys const &) = delete;
  TransitJourneys & operator=(TransitJourneys const &) = delete;

  // From the first of |points| to the last one, two at least. Keeps the time chosen before.
  void Start(std::vector<ms::LatLon> points);
  // Forgets the time chosen by the user.
  void Stop();
  // nullopt: leave now. The journey that the user selected answered another question: it is forgotten.
  void SetTime(std::optional<timetable::JourneyTime> time);
  // Before Start(): the time that the user chose for the same points before the application was closed. Once it is
  // over, they leave now.
  void RestoreTime(timetable::JourneyTime const & time);
  // Later journeys than those of the last answer, or earlier ones with ArriveBy: the next ones in order, whatever lines
  // they take, until SetTime() or other points. Where some were left out before the last of those, it goes on from
  // there, and a part of the answer may come again. The selected journey stays. Does nothing when the answer has none.
  void ShowNext();
  // By the user: the journey is frozen. It stays in the list, selected, until it arrives, another one is, or
  // SetTime().
  void Select(size_t index);
  // Closed, no search starts by itself and no feed is followed. What it shows is brought up to date when it opens.
  void SetPanelOpen(bool open);

  // By RoutingManager: the route without timetables that it looked for after NoTimetable failed, and no listener heard
  // of it. NoJourney or MissingMaps, until another search finds something else.
  void SetUntoldResult(Status result);

  View const & Get() const;
  // Called on the gui thread after every change of Get().
  void SetListener(std::function<void()> listener);
  // The same, for RoutingManager, which is told first: SetListener belongs to the user interface.
  void SetRoutingListener(std::function<void()> listener);

  // How many times the transfers on foot were worked out. Only when no search is running.
  size_t LinksBuiltForTesting() const { return m_searcher.LinksBuilt(); }

private:
  using JourneyNetworks = std::vector<TransitNetworksManager::JourneyNetwork>;

  struct Request
  {
    timetable::PlanRequest m_plan;
    JourneyNetworks m_networks;
    int64_t m_nowUtc;
    std::string m_lang;
    // Of the points. No journey is offered without them.
    std::vector<std::string> m_missingMaps;
    // To check again. Its rides refer to m_networks.
    std::optional<Shown> m_frozen;
  };

  struct Result
  {
    Status m_status = Status::NoTimetable;
    std::vector<Shown> m_journeys;
    // As in timetable::PlanResult.
    std::optional<int64_t> m_leftOutUtc;
    std::optional<timetable::WalkRouter::Path> m_walkOnly;
    std::vector<timetable::ExpiredNetwork> m_expired;
    std::optional<Shown> m_frozen;
  };

  // The journey that the user selected. Its rides refer to its own networks, which outlive their update or removal.
  struct Frozen
  {
    Shown m_shown;
    JourneyNetworks m_networks;
    int64_t m_sinceUtc;
  };

  // All that belongs to the search thread.
  class Searcher
  {
  public:
    explicit Searcher(Env const & env) : m_offset(env.m_offset), m_makeWalkRouter(env.m_makeWalkRouter) {}
    // Without meaning when cancelled.
    Result Search(Request const & request, base::Cancellable const & cancellable);
    size_t LinksBuilt() const { return m_linksBuilt; }

  private:
    timetable::StopLinks const & LinksOf(JourneyNetworks const & networks);

    timetable::UtcOffsetFn const m_offset;
    std::function<std::unique_ptr<timetable::WalkRouter>()> const m_makeWalkRouter;
    // Those that m_links was built for, in order. Weak: a removed network must not stay in memory for them.
    std::vector<std::weak_ptr<TransitNetworksManager::LoadedTimetable const>> m_linked;
    std::optional<timetable::StopLinks> m_links;
    size_t m_linksBuilt = 0;
  };

  bool IsStarted() const { return !m_points.empty(); }
  void AskAt(std::optional<timetable::JourneyTime> time, bool isNext);
  // A new question of the user: the status is Searching until its answer.
  void Ask();
  // Takes the place of the search in progress.
  void Search();
  // By itself: once the search in progress is over and the feeds have come, and only while the panel is open.
  void Refresh();
  // Whether a light feed that the journeys follow is being read, or is about to be.
  bool IsFeedExpected() const;
  void WaitForFeeds();
  void CancelSearch();
  void OnFound(Request const & request, Result result);
  void ArmTimer(uint32_t delaySec);
  void OnMinute();
  void OnNetworksChanged();

  static Frozen Freeze(Shown shown, JourneyNetworks const & networks, int64_t sinceUtc);
  // The frozen journey for a search in |networks|. nullopt when one of its timetables is not there any more: its times
  // stay as they are.
  std::optional<Shown> FrozenIn(JourneyNetworks const & networks) const;
  // False when there is nothing to forget.
  bool ForgetFrozenOnceArrived(int64_t nowUtc);

  // Builds the view again and tells the listener.
  void Publish();
  // Sets what changes in the view without a search. False when it stays the same.
  bool UpdateNetworksInfo();
  // Whether a journey of the view takes it.
  bool IsUsed(TransitNetworksManager::JourneyNetwork const & network) const;
  void Follow();
  void Notify() const;

  TransitNetworksManager & m_networks;
  Env const m_env;
  std::function<void()> m_listener, m_routingListener;

  std::vector<ms::LatLon> m_points;
  // nullopt: leave now.
  std::optional<timetable::JourneyTime> m_chosenTime;
  // m_chosenTime comes from ShowNext(). See timetable::PlanRequest::m_inOrder.
  bool m_isNext = false;
  bool m_isPanelOpen = false;
  std::optional<Frozen> m_frozen;

  // The last answer, and what it was asked with.
  std::optional<Request> m_answered;
  Result m_result;
  // At the last look: those of m_answered may be older.
  JourneyNetworks m_current;
  Status m_untoldResult = Status::Idle;
  bool m_isAsked = false;
  // The search waits for the installed timetables to be loaded.
  bool m_isWaitingForTimetables = false;
  // Something changed since the last search started.
  bool m_isRefreshDue = false;
  // The refresh waits for the feeds that are read together with the one that came first.
  bool m_isWaitingForFeeds = false;
  std::vector<std::string> m_followed;
  View m_view;

  // Of the search in progress, null when there is none.
  std::shared_ptr<base::Cancellable> m_cancellable;
  // Only the timer task armed last carries the current value; the earlier ones do nothing.
  uint64_t m_timerGeneration = 0;
  // The same, for the end of the wait.
  uint64_t m_feedsWaitGeneration = 0;

  ThreadChecker m_threadChecker;
  // Read and written on the gui thread only; cleared by the destructor so that tasks still queued there do nothing.
  std::shared_ptr<bool> m_alive = std::make_shared<bool>(true);

  Searcher m_searcher;
  // Last member, so that it is joined before anything a running search uses goes away.
  base::DelayedThreadPool m_thread;
};

// What a request of route answers. nullopt: the journeys have no answer, or not yet.
std::optional<routing::RouterResultCode> ResultOf(TransitJourneys::Status status);

std::string DebugPrint(TransitJourneys::Status status);
