#pragma once
// A notes project of two topics.
#include "kk/test/support.hpp"

namespace kk::test {

inline void vault(const test::TempDir& d) {
  test::write(d / "project.ksl", "@project vault\nlang notes\n");
  test::write(d / "blocks/plan/block.ksl", "@block plan\npurpose План\nkind group\n");
  test::write(d / "blocks/plan/start/block.ksl", "@block plan.start\npurpose Запуск\nkind leaf\n");
  test::write(d / "blocks/plan/start/note.txt", "Шаг 1: собрать команду.\nБюджет — отдельно.\n");
  test::write(d / "blocks/money/block.ksl", "@block money\npurpose Бюджет\nkind leaf\n");
  test::write(d / "blocks/money/note.txt", "100 000 на старт.\n");
}

}  // namespace kk::test
