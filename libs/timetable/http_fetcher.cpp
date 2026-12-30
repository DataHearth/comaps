#include "timetable/http_fetcher.hpp"

#include "platform/http_client.hpp"

#include "base/string_utils.hpp"

namespace timetable
{
namespace
{
double constexpr kProbeTimeoutSec = 60.0;
double constexpr kDownloadTimeoutSec = 600.0;

std::string HeaderValue(platform::HttpClient const & request, std::string const & name)
{
  for (auto const & [key, value] : request.GetHeaders())
    if (strings::EqualNoCase(key, name))
      return value;
  return {};
}

FetchResult Run(platform::HttpClient & request)
{
  request.SetFollowRedirects(true);
  request.LoadHeaders(true);

  FetchResult result;
  if (!request.RunHttpRequest())
    return result;
  if (request.ErrorCode() != 200)
  {
    result.m_refused = true;
    return result;
  }

  result.m_ok = true;
  result.m_signature = MakeSignature(HeaderValue(request, "etag"), HeaderValue(request, "last-modified"),
                                     request.UrlRequested(), request.UrlReceived());
  return result;
}
}  // namespace

FetchResult HttpFetcher::Download(std::string const & url, std::string const & toPath)
{
  platform::HttpClient request(url);
  request.SetReceivedFile(toPath);
  request.SetTimeout(kDownloadTimeoutSec);
  return Run(request);
}

FetchResult HttpFetcher::Probe(std::string const & url)
{
  platform::HttpClient request(url);
  request.SetHttpMethod("HEAD");
  request.SetTimeout(kProbeTimeoutSec);
  return Run(request);
}
}  // namespace timetable
