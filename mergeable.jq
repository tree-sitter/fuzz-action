def unwrap:
  if type == "object" and has("content") then
    .content | unwrap
  else
    .
  end;

def c_array(empty_val):
  if length > 0 then join(", ") else empty_val end;

(.externals // [] | map(unwrap)) as $exts |
(.mergeable_externals // [] | map(unwrap)) as $mergeable |
(.extras // [] | map(unwrap)) as $extras |
($exts | length) as $count |
(if $count > 0 then $count else 1 end) as $size |

[ $exts[] | . as $e | any($mergeable[]; . == $e) and (any($extras[]; . == $e) | not) ] as $mask |
[ $exts[] | (.name // .value // "<external>") | @json ] as $names |

"#pragma once",
"#include <stdbool.h>",
"#define EXTERNAL_TOKEN_COUNT \($count)",
"static const bool MERGEABLE_MASK[\($size)] = { \($mask | map(tostring) | c_array("false")) };",
"static const char *const EXTERNAL_TOKEN_NAMES[\($size)] = { \($names | c_array("\"\"")) };"
