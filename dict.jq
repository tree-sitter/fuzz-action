def hex: "0123456789abcdef"[. : . + 1];

def to_utf8:
  if . < 128 then
    [.]
  elif . < 2048 then
    [192 + (. / 64 | floor), 128 + (. % 64)]
  elif . < 65536 then
    [224 + (. / 4096 | floor), 128 + ((. / 64 | floor) % 64), 128 +
    (. % 64)]
  else
    [
      240 + (. / 262144 | floor),
      128 + ((. / 4096 | floor) % 64),
      128 + ((. / 64 | floor) % 64),
      128 + (. % 64)
    ]
  end;

def fmt_byte:
  if . == 34 then "\\\""
  elif . == 92 then "\\\\"
  elif . >= 32 and . <= 126 then [.] | implode
  else "\\x" + ((. / 16 | floor) | hex) + ((. % 16) | hex)
  end;

"# Generated from grammar.json",
(
  [
    ..
    | select(.type? == "STRING" or (.type? == "ALIAS" and .named? ==
    false))
    | .value
    | select(type == "string" and utf8bytelength > 0 and
    utf8bytelength <= 64)
  ]
  | unique[]
  | "\"" + ([explode[] | to_utf8[] | fmt_byte] | join("")) + "\""
)
