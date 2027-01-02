#pragma once
// What a file of Python or JavaScript calls the things it imports: `from pkg import mod as m`, `import { total as t } from "./price.js"`,
// `const { tax: vat } = require("@acme/core")` (docs/adr/0124). Read from the text; the facts keep only where an import leads.
#include <map>
#include <string>
#include <vector>

namespace kk::edit {

struct Brought {
  struct Name {
    std::string file;
    std::string name;  // in that file; "" = the module itself, "default" = what it exports without a name
    bool called = false;  // the module itself may be a function too: const total = require("./total")
  };
  std::map<std::string, Name> names;    // by the name this file has for it
  std::map<std::string, Name> exports;  // by the name others know it by, where that is another one
  std::vector<std::string> all;         // files whose every name is one of this file: `from x import *`, `export * from "./x"`
};

// `text`: the content of every code file, and of the files package.json, which say the name and the first file of a package.
std::map<std::string, Brought> brought(const std::map<std::string, std::string>& text);

}  // namespace kk::edit
