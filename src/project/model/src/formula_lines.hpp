#pragma once
// The lines area, part, give, need and proof of a card, read and written (docs/adr/0095).
#include <string>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/project/claim.hpp"
#include "kk/project/ksl.hpp"

namespace kk::project {

Result<AreaDecl> parse_area(const Record& rec, const Line& l);
// A line for a part that is there already goes on with its list.
VoidResult parse_part(const Record& rec, const Line& l, std::vector<PartDecl>& parts);
Result<Give> parse_give(const Record& rec, const Line& l);
Result<Need> parse_need(const Record& rec, const Line& l);
Result<Proof> parse_proof(const Record& rec, const Line& l);

void emit_area(std::string& out, const AreaDecl& a);
void emit_part(std::string& out, const PartDecl& p);
void emit_give(std::string& out, const Give& g);
void emit_need(std::string& out, const Need& n);
void emit_proof(std::string& out, const Proof& p);

}  // namespace kk::project
