#include "jilog/jilog.hpp"
#include "test_harness.hpp"

#include <cmath>
#include <sstream>

TEST_CASE("parse_primitives_and_whitespace") {
  CHECK(jilog::parse("  null \n\t ").is_blank());
  CHECK(jilog::parse("\xEF\xBB\xBF true ").as_flag() == true);
  CHECK(jilog::parse("false").as_flag() == false);
  CHECK(jilog::parse("0").as_number() == 0.0);
  CHECK(std::signbit(jilog::parse("-0").as_number()) == true);
  CHECK(jilog::parse("-42.5").as_number() == -42.5);
  CHECK(jilog::parse("1.25e+2").as_number() == 125.0);
  CHECK(jilog::parse("9007199254740991").as_number() == 9007199254740991.0);
}

TEST_CASE("parse_strings_escapes_and_utf8") {
  // "\xD0\x9F\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82" == "Привет" in UTF-8
  auto n = jilog::parse("\"\xD0\x9F\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82\\n\\t\\\"\\\\\\/"
                        "\\b\\f\\r\\u0041\\uD83D\\uDE00\"");
  CHECK(n.is_text());
  CHECK(n.as_text() ==
        "\xD0\x9F\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82\n\t\"\\/\b\f\rA\xF0\x9F\x98\x80");
}

TEST_CASE("parse_containers_and_stream") {
  std::istringstream iss("{ _key1 : [ 1 , true , null , { nested_2 : \"ok\" } ] }");
  jilog::node doc = jilog::parse(iss);
  CHECK(doc.is_table());
  CHECK(doc.contains("_key1"));
  CHECK(doc["_key1"].size() == 4);
  CHECK(doc["_key1"][0].as_number() == 1.0);
  CHECK(doc["_key1"][1].as_flag() == true);
  CHECK(doc["_key1"][2].is_blank());
  CHECK(doc["_key1"][3]["nested_2"].as_text() == "ok");
}

TEST_CASE("kd1_duplicate_key_variant_v1") {
  const char *kd1 = "{\n"
                    "  service: \"metrics-ingest\",\n"
                    "  enabled: true,\n"
                    "  meta: { unit: \"ms\", unit: \"sec\" }\n"
                    "}\n";

  bool caught = false;
  try {
    (void)jilog::parse(kd1);
  } catch (const jilog::syntax_error &e) {
    caught = true;
    CHECK(e.pos().has_value());
    CHECK(e.pos()->line == 4);
    CHECK(e.pos()->column == 23);
  }
  CHECK(caught);
}

TEST_CASE("kd2_forbidden_comment_variant_v1") {
  const char *kd2 = "{\n"
                    "  a: 1, // comment forbidden in C=3\n"
                    "  b: [10, 20]\n"
                    "}\n";

  bool caught = false;
  try {
    (void)jilog::parse(kd2);
  } catch (const jilog::syntax_error &e) {
    caught = true;
    CHECK(e.pos().has_value());
    CHECK(e.pos()->line == 2);
    CHECK(e.pos()->column == 9);
  }
  CHECK(caught);
}

TEST_CASE("syntax_errors_variant_rules") {
  CHECK_THROWS_AS(jilog::parse("{\"a\": 1}"), jilog::syntax_error);
  CHECK_THROWS_AS(jilog::parse("{1a: 1}"), jilog::syntax_error);
  CHECK_THROWS_AS(jilog::parse("[1, 2,]"), jilog::syntax_error);
  CHECK_THROWS_AS(jilog::parse("{a: 1,}"), jilog::syntax_error);
  CHECK_THROWS_AS(jilog::parse("9007199254740992"), jilog::syntax_error);
  CHECK_THROWS_AS(jilog::parse("-9007199254740992"), jilog::syntax_error);
  CHECK_THROWS_AS(jilog::parse("01"), jilog::syntax_error);
  CHECK_THROWS_AS(jilog::parse("   "), jilog::syntax_error);
  CHECK_THROWS_AS(jilog::parse("1 2"), jilog::syntax_error);
  CHECK_THROWS_AS(jilog::parse("[1, 2"), jilog::syntax_error);
  CHECK_THROWS_AS(jilog::parse("{a: 1"), jilog::syntax_error);
  CHECK_THROWS_AS(jilog::parse("\"abc"), jilog::syntax_error);
  CHECK_THROWS_AS(jilog::parse("\"\\x20\""), jilog::syntax_error);
  CHECK_THROWS_AS(jilog::parse("\"\\u123\""), jilog::syntax_error);
  CHECK_THROWS_AS(jilog::parse("\"\\uD800\""), jilog::syntax_error);
  CHECK_THROWS_AS(jilog::parse("\"\\uDC00\""), jilog::syntax_error);
  CHECK_THROWS_AS(jilog::parse("\"\xFF\""), jilog::syntax_error);
  CHECK_THROWS_AS(jilog::parse("tru"), jilog::syntax_error);
}

TEST_CASE("max_depth_limit") {
  jilog::parse_options opts;
  opts.max_depth = 2;
  CHECK(jilog::parse("[[1]]", opts).is_list());
  CHECK_THROWS_AS(jilog::parse("[[[1]]]", opts), jilog::syntax_error);
  CHECK_THROWS_AS(jilog::parse("{a:{b:{c:1}}}", opts), jilog::syntax_error);
}

TEST_CASE("writer_compact_pretty_and_roundtrip") {
  jilog::node root = jilog::node::make_table();
  // "\xD0\xA2\xD0\xB5\xD1\x81\xD1\x82" == "Тест" in UTF-8
  root.set("title", "\xD0\xA2\xD0\xB5\xD1\x81\xD1\x82\nline");
  root.set("neg_zero", -0.0);
  root.set("empty_arr", jilog::node::make_list());
  root.set("empty_obj", jilog::node::make_table());

  jilog::node arr = jilog::node::make_list();
  arr.push_back(1);
  arr.push_back(false);
  arr.push_back(nullptr);
  root.set("items", std::move(arr));

  std::string compact = jilog::to_string(root);
  std::string expected =
      "{title:\"\xD0\xA2\xD0\xB5\xD1\x81\xD1\x82\\nline\",neg_zero:-0,empty_arr:[],empty_obj:{},"
      "items:[1,false,null]}";
  CHECK(compact == expected);

  std::string pretty = jilog::to_string(root, {.pretty = true, .indent_size = 2});
  jilog::node parsed_compact = jilog::parse(compact);
  jilog::node parsed_pretty = jilog::parse(pretty);

  CHECK(parsed_compact == root);
  CHECK(parsed_pretty == root);

  jilog::node bad_key = jilog::node::make_table();
  bad_key.set("bad-key", 1);
  CHECK_THROWS_AS(jilog::to_string(bad_key), jilog::error);
}