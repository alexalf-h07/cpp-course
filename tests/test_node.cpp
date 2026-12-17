#include "jilog/jilog.hpp"
#include "test_harness.hpp"

TEST_CASE("node_deep_copy") {
  jilog::node orig = jilog::node::make_table();
  jilog::node arr = jilog::node::make_list();
  arr.push_back(10);
  arr.push_back("hello");
  orig.set("items", std::move(arr));

  jilog::node copy = orig;
  copy["items"][0] = 999;

  CHECK(orig["items"][0].as_number() == 10.0);
  CHECK(copy["items"][0].as_number() == 999.0);
}

TEST_CASE("node_move_semantics") {
  jilog::node src = jilog::node::make_list();
  src.push_back(true);

  jilog::node dst = std::move(src);
  CHECK(dst.is_list());
  CHECK(dst[0].as_flag() == true);
  CHECK(src.is_blank());
}

TEST_CASE("node_type_errors_and_bounds") {
  jilog::node num(42);
  CHECK_THROWS_AS(num.as_flag(), jilog::type_error);
  CHECK_THROWS_AS(num.as_text(), jilog::type_error);
  CHECK_THROWS_AS(num[0], jilog::type_error);
  CHECK_THROWS_AS(num["key"], jilog::type_error);

  jilog::node arr = jilog::node::make_list();
  arr.push_back(1);
  CHECK_THROWS_AS(arr[1], jilog::type_error);

  jilog::node tbl = jilog::node::make_table();
  tbl.set("a", 1);
  CHECK_THROWS_AS(tbl["missing"], jilog::type_error);
}

TEST_CASE("node_deep_equality_and_insertion_order") {
  jilog::node t1 = jilog::node::make_table();
  t1.set("a", 1);
  t1.set("b", 2);

  jilog::node t2 = jilog::node::make_table();
  t2.set("a", 1);
  t2.set("b", 2);

  jilog::node t3 = jilog::node::make_table();
  t3.set("b", 2);
  t3.set("a", 1);

  CHECK(t1 == t2);
  CHECK(t1 != t3);
  CHECK(jilog::node(0.0) != jilog::node(-0.0));
}

int main() {
  return run_all_tests();
}