#include "testing/testing.hpp"

#include "platform/http_client.hpp"
#include "platform/platform.hpp"

#include "base/file_name_utils.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <fstream>
#include <functional>
#include <iterator>
#include <mutex>
#include <string>
#include <thread>
#include <utility>

namespace http_client_curl_tests
{
using platform::HttpClient;

class LocalServer
{
public:
  using Responder = std::function<std::string(std::string const & path, std::string const & base)>;

  explicit LocalServer(Responder responder) : m_responder(std::move(responder))
  {
    m_socket = socket(AF_INET, SOCK_STREAM, 0);
    TEST_GREATER_OR_EQUAL(m_socket, 0, ());
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    TEST_EQUAL(bind(m_socket, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)), 0, ());
    TEST_EQUAL(listen(m_socket, 16), 0, ());
    socklen_t len = sizeof(addr);
    TEST_EQUAL(getsockname(m_socket, reinterpret_cast<sockaddr *>(&addr), &len), 0, ());
    m_base = "http://127.0.0.1:" + std::to_string(ntohs(addr.sin_port));
    m_thread = std::thread([this] { Serve(); });
  }

  ~LocalServer()
  {
    m_stop = true;
    m_thread.join();
    close(m_socket);
  }

  std::string Url(std::string const & path) const { return m_base + path; }
  int Requests() const { return m_requests; }

  std::string LastPath() const
  {
    std::lock_guard lock(m_mutex);
    return m_lastPath;
  }

private:
  void Serve()
  {
    while (!m_stop)
    {
      pollfd pfd{m_socket, POLLIN, 0};
      if (poll(&pfd, 1, 50 /* ms */) <= 0)
        continue;
      int const client = accept(m_socket, nullptr, nullptr);
      if (client < 0)
        continue;

      std::string request;
      char buffer[4096];
      while (request.find("\r\n\r\n") == std::string::npos)
      {
        auto const received = recv(client, buffer, sizeof(buffer), 0);
        if (received <= 0)
          break;
        request.append(buffer, static_cast<size_t>(received));
      }
      ++m_requests;

      auto const pathStart = request.find(' ') + 1;
      auto const path = request.substr(pathStart, request.find(' ', pathStart) - pathStart);
      {
        std::lock_guard lock(m_mutex);
        m_lastPath = path;
      }
      auto const response = m_responder(path, m_base);
      send(client, response.data(), response.size(), MSG_NOSIGNAL);
      close(client);
    }
  }

  Responder m_responder;
  int m_socket = -1;
  std::string m_base;
  std::atomic<bool> m_stop = false;
  std::atomic<int> m_requests = 0;
  mutable std::mutex m_mutex;
  std::string m_lastPath;
  std::thread m_thread;
};

std::string Redirect(std::string const & location)
{
  return "HTTP/1.1 302 Found\r\nLocation: " + location + "\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
}

std::string Ok(std::string const & body)
{
  return "HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
}

std::string ShellPayload(std::string const & marker)
{
  return "$(touch${IFS}" + marker + ")";
}

std::string ReadFile(std::string const & path)
{
  std::ifstream in(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

UNIT_TEST(HttpClientCurl_RedirectLoopStops)
{
  LocalServer server([redirects = 0](std::string const &, std::string const & base) mutable
  {
    if (++redirects > 50)
      return Ok("final");
    return Redirect(base + "/loop");
  });

  HttpClient request(server.Url("/loop"));
  request.SetFollowRedirects(true);
  TEST(!request.RunHttpRequest(), ());
  TEST_LESS(server.Requests(), 50, ());
}

UNIT_TEST(HttpClientCurl_UrlIsNotRunByShell)
{
  auto const marker = GetPlatform().TmpPathForFile("http_client_curl_url_", ".marker");
  LocalServer server([](std::string const &, std::string const &) { return Ok("final"); });

  HttpClient request(server.Url("/final" + ShellPayload(marker)));
  TEST(request.RunHttpRequest(), ());
  TEST_EQUAL(request.ErrorCode(), 200, ());
  TEST_EQUAL(server.LastPath(), "/final" + ShellPayload(marker), ());
  TEST(!Platform::IsFileExistsByFullPath(marker), ());
  Platform::RemoveFileIfExists(marker);
}

UNIT_TEST(HttpClientCurl_RedirectLocationIsNotRunByShell)
{
  auto const marker = GetPlatform().TmpPathForFile("http_client_curl_location_", ".marker");
  LocalServer server([&marker](std::string const & path, std::string const & base)
  {
    if (path == "/inj")
      return Redirect(base + "/final" + ShellPayload(marker));
    return Ok("final");
  });

  HttpClient request(server.Url("/inj"));
  request.SetFollowRedirects(true);
  TEST(request.RunHttpRequest(), ());
  TEST_EQUAL(request.ErrorCode(), 200, ());
  TEST_EQUAL(server.LastPath(), "/final" + ShellPayload(marker), ());
  TEST(!Platform::IsFileExistsByFullPath(marker), ());
  Platform::RemoveFileIfExists(marker);
}

UNIT_TEST(HttpClientCurl_ReceivedFileInDirectoryWithSpace)
{
  auto const dir = GetPlatform().TmpPathForFile("http client curl ", "");
  TEST(Platform::MkDirChecked(dir), ());
  LocalServer server([](std::string const &, std::string const &) { return Ok("final"); });

  auto const output = base::JoinPath(dir, "out");
  HttpClient request(server.Url("/final"));
  request.SetReceivedFile(output);
  TEST(request.RunHttpRequest(), ());
  TEST_EQUAL(request.ErrorCode(), 200, ());
  TEST_EQUAL(ReadFile(output), "final", ());
  TEST(Platform::RmDirRecursively(dir), ());
}
}  // namespace http_client_curl_tests
