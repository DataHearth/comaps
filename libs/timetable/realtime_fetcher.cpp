#include "timetable/realtime_fetcher.hpp"

#include "platform/http_client.hpp"
#include "platform/platform.hpp"

#include "coding/internal/file_data.hpp"
#include "coding/url.hpp"

#include "base/string_utils.hpp"

#include <algorithm>
#include <string_view>

namespace timetable
{
namespace
{
double constexpr kRequestTimeoutSec = 60.0;
int constexpr kMaxRedirects = 5;
std::string_view constexpr kKeyHeader = "apikey";

bool IsHttps(std::string_view url)
{
  std::string_view constexpr kHttps = "https://";
  return url.size() > kHttps.size() &&
         strings::EqualNoCase(std::string(url.substr(0, kHttps.size())), std::string(kHttps));
}

// Replaces the value of every |param| of the query; false when the query has no such parameter.
bool ReplaceQueryParam(std::string & url, std::string const & param, std::string const & value)
{
  auto const fragmentStart = url.find('#');
  auto const queryStart = url.find('?');
  if (queryStart == std::string::npos || queryStart > fragmentStart)
    return false;
  auto const queryEnd = std::min(fragmentStart, url.size());

  std::string query;
  bool found = false;
  size_t begin = queryStart + 1;
  while (begin <= queryEnd)
  {
    auto const end = std::min(url.find('&', begin), queryEnd);
    std::string_view const component(url.data() + begin, end - begin);
    if (begin != queryStart + 1)
      query += '&';
    if (component.substr(0, component.find('=')) == param)
    {
      query += param + '=' + url::UrlEncode(value);
      found = true;
    }
    else
    {
      query += component;
    }
    begin = end + 1;
  }

  if (found)
    url.replace(queryStart + 1, queryEnd - queryStart - 1, query);
  return found;
}

int RunRequest(platform::HttpClient & request, std::string const & toPath)
{
  request.SetReceivedFile(toPath);
  request.SetTimeout(kRequestTimeoutSec);
  if (!request.RunHttpRequest())
    return 0;
  return request.ErrorCode() > 0 ? request.ErrorCode() : 0;
}

struct Landing
{
  std::string m_url;
  int m_status = 0;
};

// Follows the redirects of |url| without sending anything but the address.
Landing LandWithoutKey(std::string url, std::string const & toPath)
{
  for (int redirects = 0; redirects <= kMaxRedirects; ++redirects)
  {
    platform::HttpClient request(url);
    request.SetFollowRedirects(false);
    int const status = RunRequest(request, toPath);
    bool const redirected = status >= 300 && status < 400 && !request.UrlReceived().empty() &&
                            request.UrlReceived() != request.UrlRequested();
    if (!redirected)
      return {std::move(url), status};
    url = ResolveLocation(url, request.UrlReceived());
  }
  return {};
}

RtResponse FinishResponse(RtResponse response, std::string const & toPath)
{
  if (response.m_status == 200)
  {
    if (!base::GetFileSize(toPath, response.m_size))
      response.m_status = 0;
  }
  if (response.m_status != 200 && Platform::IsFileExistsByFullPath(toPath))
    base::DeleteFileX(toPath);
  return response;
}
}  // namespace

std::string ResolveLocation(std::string const & base, std::string const & location)
{
  auto const schemeEnd = base.find("://");
  auto const colon = location.find(':');
  if (colon != std::string::npos && location.find_first_of("/?#") > colon)
    return location;
  if (schemeEnd == std::string::npos)
    return location;
  if (location.starts_with("//"))
    return base.substr(0, schemeEnd + 1) + location;

  auto const pathStart = std::min(base.find_first_of("/?#", schemeEnd + 3), base.size());
  if (location.starts_with('/'))
    return base.substr(0, pathStart) + location;

  auto const pathEnd = std::min(base.find_first_of("?#", pathStart), base.size());
  if (location.starts_with('?'))
    return base.substr(0, pathEnd) + location;
  auto const lastSlash = base.rfind('/', pathEnd - 1);
  if (lastSlash == std::string::npos || lastSlash < pathStart)
    return base.substr(0, pathStart) + '/' + location;
  return base.substr(0, lastSlash + 1) + location;
}

bool ShouldSendKey(int landingStatus)
{
  return landingStatus == 401 || landingStatus == 403;
}

std::optional<PreparedRequest> PrepareRequest(std::string const & finalUrl, RealtimeFeed const & feed,
                                              RealtimeKey const & key)
{
  PreparedRequest request;
  request.m_url = finalUrl;
  if (feed.m_access == RealtimeFeed::Access::Open)
    return request;
  if (key.m_secret.empty() || !IsHttps(finalUrl))
    return std::nullopt;

  switch (feed.m_access)
  {
  case RealtimeFeed::Access::Open: break;
  case RealtimeFeed::Access::Basic:
    request.m_user = key.m_user;
    request.m_password = key.m_secret;
    break;
  case RealtimeFeed::Access::Header: request.m_headers.emplace_back(kKeyHeader, key.m_secret); break;
  case RealtimeFeed::Access::Query:
    if (feed.m_param.empty() || !ReplaceQueryParam(request.m_url, feed.m_param, key.m_secret))
      return std::nullopt;
    break;
  }
  return request;
}

RtResponse HttpRealtimeFetcher::Get(RealtimeFeed const & feed, RealtimeKey const & key, std::string const & toPath)
{
  RtResponse response;
  if (feed.m_access == RealtimeFeed::Access::Open)
  {
    platform::HttpClient request(feed.m_url);
    request.SetFollowRedirects(true);
    response.m_status = RunRequest(request, toPath);
    return FinishResponse(response, toPath);
  }

  auto const landing = LandWithoutKey(feed.m_url, toPath);
  response.m_status = landing.m_status;
  if (landing.m_url.empty() || key.m_secret.empty() || !ShouldSendKey(landing.m_status))
    return FinishResponse(response, toPath);

  auto const prepared = PrepareRequest(landing.m_url, feed, key);
  if (!prepared)
    return FinishResponse({}, toPath);

  platform::HttpClient request(prepared->m_url);
  request.SetFollowRedirects(false);
  if (feed.m_access == RealtimeFeed::Access::Basic)
    request.SetUserAndPassword(prepared->m_user, prepared->m_password);
  for (auto const & [name, value] : prepared->m_headers)
    request.SetRawHeader(name, value);
  response.m_keySent = true;
  response.m_status = RunRequest(request, toPath);
  return FinishResponse(response, toPath);
}
}  // namespace timetable
