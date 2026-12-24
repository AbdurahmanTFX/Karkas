#pragma once
// Finds what answers a request by its method and path and takes the path apart. No locks.
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace router {

using Route = std::string;  // put the type of your project here, say a function

struct Found {
  std::optional<Route> route;                 // nothing: 405 when `allowed` has methods, else 404
  std::map<std::string, std::string> params;  // {"id", "7"}
  std::vector<std::string> allowed;           // the methods this path has
};

class Router {
 public:
  void add(const std::string& method, const std::string& pattern, Route route);  // "/notes/{id}": {id} takes one part of the path
  Found find(const std::string& method, const std::string& path) const;          // the path without what follows '?'

 private:
  struct Entry {
    std::string method;
    std::vector<std::string> parts;
    Route route;
  };
  std::vector<Entry> entries_;
};

}  // namespace router
