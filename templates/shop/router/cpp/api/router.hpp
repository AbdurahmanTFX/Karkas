#pragma once
// Finds what answers a request by its method and path and takes the path apart. No locks.
#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace router {

template <class Route>
struct Found {
  std::optional<Route> route;                 // nothing: 405 when `allowed` has methods, else 404
  std::map<std::string, std::string> params;  // {"id", "7"}
  std::vector<std::string> allowed;           // the methods this path has
};

// The patterns alone, each known by its number; Router puts the routes to them.
class Paths {
 public:
  void add(const std::string& method, const std::string& pattern);
  Found<std::size_t> find(const std::string& method, const std::string& path) const;

 private:
  struct Entry {
    std::string method;
    std::vector<std::string> parts;
  };
  std::vector<Entry> entries_;
};

// Route: any type that can be copied, say a function that answers the request.
template <class Route>
class Router {
 public:
  // "/notes/{id}": {id} takes one part of the path.
  void add(const std::string& method, const std::string& pattern, Route route) {
    paths_.add(method, pattern);
    routes_.push_back(std::move(route));
  }

  // The path without what follows '?'.
  Found<Route> find(const std::string& method, const std::string& path) const {
    auto at = paths_.find(method, path);
    return {at.route ? std::optional<Route>(routes_[*at.route]) : std::nullopt, std::move(at.params), std::move(at.allowed)};
  }

 private:
  Paths paths_;
  std::vector<Route> routes_;
};

}  // namespace router
