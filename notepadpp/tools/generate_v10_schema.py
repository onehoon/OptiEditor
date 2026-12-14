import argparse
import json
from pathlib import Path


def cpp_string(value: str) -> str:
    # JSON string escapes are valid C++ string-literal escapes for this catalog.
    return json.dumps(value, ensure_ascii=True)


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--input", required=True)
    parser.add_argument("--output", required=True)
    args = parser.parse_args()

    document = json.loads(Path(args.input).read_text(encoding="utf-8"))
    if document.get("schemaId") != "optiscaler.v10.master":
        raise SystemExit("Expected the checked-in OptiScaler V10 master catalog.")
    settings = document["settings"]
    if len(settings) != document.get("settingCount"):
        raise SystemExit("The V10 catalog setting count does not match its settings array.")

    lines = [
        "// Generated from schema/optiscaler-v10-master.json. Do not edit.",
        "#include \"OptiEditor/Schema.h\"",
        "",
        "namespace optieditor {",
        "const std::vector<SchemaSetting>& V10Schema() {",
        "    static const std::vector<SchemaSetting> settings = {",
    ]
    for item in settings:
        minimum = "std::nullopt" if item["minimum"] is None else f"std::optional<double>{{{float(item['minimum'])!r}}}"
        maximum = "std::nullopt" if item["maximum"] is None else f"std::optional<double>{{{float(item['maximum'])!r}}}"
        minimum_integer = "std::nullopt"
        maximum_integer = "std::nullopt"
        if item["valueType"] == "integer":
            minimum_integer = "std::optional<std::int64_t>{-2147483648LL}"
            maximum_integer = "std::optional<std::int64_t>{2147483647LL}"
            for key, target in (("minimum", "minimum_integer"), ("maximum", "maximum_integer")):
                value = item[key]
                if value is not None:
                    if isinstance(value, bool) or int(value) != value:
                        raise SystemExit(f"Expected an integer {key} for {item['id']}.")
                    if target == "minimum_integer":
                        minimum_integer = f"std::optional<std::int64_t>{{{int(value)}LL}}"
                    else:
                        maximum_integer = f"std::optional<std::int64_t>{{{int(value)}LL}}"
        options = ", ".join(cpp_string(option["value"]) for option in item["options"])
        lines.append(
            "        {" + ", ".join((
                cpp_string(item["id"]), cpp_string(item["section"]), cpp_string(item["key"]),
                cpp_string(item["valueType"]), cpp_string(item["defaultValue"]),
                cpp_string(item["input"]), cpp_string(item["optionsMode"]),
                "true" if item["supportsAuto"] else "false", minimum, maximum,
                "{" + options + "}", minimum_integer, maximum_integer,
            )) + "},"
        )
    lines.extend(["    };", "    return settings;", "}", "}", ""])
    output = Path(args.output)
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_text("\n".join(lines), encoding="utf-8", newline="\n")


if __name__ == "__main__":
    main()
