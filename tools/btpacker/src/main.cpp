#include "CLI.hpp"
#include "Terminal.hpp"

#include <filesystem>
#include <iostream>
#include <string>
#include <unordered_map>

#include "Manifest.hpp"
#include "ManifestGenerator.hpp"
#include "ManifestParser.hpp"
#include "Packer.hpp"

namespace cli = Blackthorn::Tools;
namespace term = Blackthorn::Terminal;

namespace {

/// @brief Supplementary help content with no equivalent in the option/
/// positional schema, printed after the auto-generated top-level help.
inline std::string kSupplementaryHelp =
	term::colorize("Asset ID derivation (generate-manifest):\n", term::Color::Yellow) +
	"  IDs are derived from each file's path relative to the scanned root.\n"
	"\n" +
	term::colorize("File types (generate-manifest):\n", term::Color::Yellow) +
	"  Each file's type comes from its extension: the built-in table first, then any\n"
	"  --type-map files. Files with an unmapped extension are packed as\n"
	"  blackthorn.raw unless --no-raw is given. .btp, .key and .pub files are never\n"
	"  packed, whatever the options.\n"
	"\n"
	"  A --type-map file is JSON; both sections are optional:\n"
	"    {\n"
	"        \"extensions\": { \".vox\": \"com.example.voxel-world\" },\n"
	"        \"types\":      { \"com.example.voxel-world\": { \"compress\": false } }\n"
	"    }\n"
	"  Mappings can add extensions but never override built-in ones. The\n"
	"  'blackthorn.' namespace is reserved for engine types.\n"
	"\n" +
	term::colorize("Command examples:\n", term::Color::Yellow) +
	"  btpacker generate-manifest --assets assets/ --output data/base.btp --manifest data/base.pack.json\n"
	"  btpacker generate-manifest --assets assets/ --output data/base.btp --manifest data/base.pack.json --exclude video --exclude tmp\n"
	"  btpacker generate-manifest assets/ data/base.pack.json --type-map types.json --exclude-ext .psd --no-raw\n"
	"  btpacker pack              --manifest data/base.pack.json\n"
	"  btpacker pack              --manifest data/base.pack.json --level 6\n"
	"  btpacker verify             data/base.btp\n"
	"  btpacker list               data/base.btp\n"
	"  btpacker unpack             data/base.btp ./unpacked\n";


void printCommandHelp(const cli::Command& command, const cli::ParseResult& result) {
	if (auto topic = result.helpTopic())
		std::cout << command.help(*topic);
	else
		std::cout << command.help();
}

int cmdPack(const cli::ParseResult& args) {
	const auto& manifestPath = args.get<std::string>("manifest");
	const std::string& inputPath = args.positional("input");
	const std::string& outputPath = args.positional("output");

	auto manifest = BTPacker::ManifestParser::parse(manifestPath);
	if (!manifest)
		return 1;

	if (args.specified("level"))
		manifest->compressionLevel = args.get<int>("level");

	if (args.get<bool>("no-symbols"))
		manifest->writeSymbolTable = false;

	std::cout << "packing '" << outputPath << "'...\n";

	const bool ok = BTPacker::Packer::pack(*manifest, {.input=inputPath, .output=outputPath}, std::cout);
	if (ok) {
		std::cout << "\ndone.\n";
	} else {
		std::cerr << "\nbtpacker: pack failed.\n";
	}

	return ok ? 0 : 1;
}

int cmdGenManifest(const cli::ParseResult& args) {
	BTPacker::ManifestGenerator::Options opts;
	opts.compressionLevel = args.get<int>("level");
	opts.writeSymbolTable = !args.get<bool>("no-symbols");
	opts.input = args.positional("input");
	opts.output = args.positional("output");

	if (args.specified("root"))
		opts.root = args.get<std::string>("root");

	if (args.specified("exclude"))
		opts.excludeDirs = args.get_all<std::string>("exclude");

	if (args.specified("exclude-ext"))
		opts.excludeExtensions = args.get_all<std::string>("exclude-ext");

	if (args.specified("type-map"))
		opts.typeMapFiles = args.get_all<std::string>("type-map");

	opts.collectRaw = !args.get<bool>("no-raw");

	std::cout << "scanning " << opts.input << "...\n";

	const bool ok = BTPacker::ManifestGenerator::generate(opts, std::cout);
	if (ok) {
		std::cout << "\ndone.\n";
	} else {
		std::cerr << "\nbtpacker: generate-manifest failed.\n";
	}

	return ok ? 0 : 1;
}

int cmdVerify(const cli::ParseResult& args) {
	const std::string& btpPath = args.positional("file");

	if (!std::filesystem::exists(btpPath)) {
		std::cerr << term::colorize("btpacker: error: ", term::Color::Red, stderr) << "file not found: '" << btpPath << "'\n";
		return 1;
	}

	const bool ok = BTPacker::Packer::verify(btpPath, std::cout);
	if (ok) {
		std::cout << "\nall entries OK.\n";
	} else {
		std::cerr << "\nbtpacker: verify found errors.\n";
	}

	return ok ? 0 : 1;
}

int cmdList(const cli::ParseResult& args) {
	const std::string& btpPath = args.positional("file");

	if (!std::filesystem::exists(btpPath)) {
		std::cerr << term::colorize("btpacker: error: ", term::Color::Red, stderr) << "file not found: '" << btpPath << "'\n";
		return 1;
	}

	const bool ok = BTPacker::Packer::list(btpPath, std::cout);
	return ok ? 0 : 1;
}

int cmdUnpack(const cli::ParseResult& args) {
	const std::string& btpPath = args.positional("file");
	const std::string& outDir = args.positional("output");

	if (!std::filesystem::exists(btpPath)) {
		std::cerr << term::colorize("btpacker: error: ", term::Color::Red, stderr) << "file not found: '" << btpPath << "'\n";
		return 1;
	}

	const bool ok = BTPacker::Packer::unpack(btpPath, outDir, std::cout);

	if (ok) {
		std::cout << "\ndone.\n";
	} else {
		std::cerr << "\nbtpacker: unpack encountered errors.\n";
	}

	return ok ? 0 : 1;
}

} // anonymous namespace

int main(int argc, char** argv) {
	cli::Command app{"btpacker", "Blackthorn asset pack tool"};

	cli::Command& packCmd = app.command("pack", "Read a manifest and produce a .btp pack file.");
	packCmd.option("manifest", 'm')
		.value<std::string>()
		.help("Path to the .pack.json manifest.")
		.required();
	packCmd.option("level", 'l')
		.value<int>()
		.help("zstd compression level. Overrides the manifest value. Lower = faster "
			"decompression; higher = smaller file. Default: 3.")
		.range(1, 22);
	packCmd.option("no-symbols")
		.flag()
		.help("Do not write a debug symbol table.");
	packCmd.positional("input")
		.help("Asset directory to be packed using the manifest.")
		.required();
	packCmd.positional("output")
		.help("Path to output the packed asset file to.")
		.required();

	cli::Command& genManifestCmd = app.command("generate-manifest", "Scan an asset directory and auto-generate a manifest.");
	genManifestCmd.option("root", 'r')
		.value<std::string>()
		.help("Name to use as the virtual root directory in the pack.");
	genManifestCmd.option("exclude", 'x')
		.value<std::string>()
		.help("Skip a subdirectory by name. May be repeated, e.g. --exclude video --exclude tmp.")
		.repeatable();
	genManifestCmd.option("no-symbols")
		.flag()
		.help("Write 'symbol_table: false' into the manifest.");
	genManifestCmd.option("type-map", 't')
		.value<std::string>()
		.help("JSON file mapping extra file extensions to type IDs (see 'btpacker --help'). May be repeated.")
		.repeatable();
	genManifestCmd.option("exclude-ext")
		.value<std::string>()
		.help("Skip files with this extension, e.g. --exclude-ext .psd. May be repeated.")
		.repeatable();
	genManifestCmd.option("no-raw")
		.flag()
		.help("Skip files with unmapped extensions instead of packing them as blackthorn.raw.");
	genManifestCmd.option("level", 'l')
		.value<int>()
		.help("Compression level written into the manifest.")
		.defaultValue(3)
		.range(1, 22);
	genManifestCmd.positional("input")
		.required()
		.help("Directory to scan for assets.");
	genManifestCmd.positional("output")
		.required()
		.help("Path to write the generated manifest.");

	cli::Command& verifyCmd = app.command("verify", "Check every entry in a .btp file for corruption.");
	verifyCmd.positional("file").help("Path to the .btp file.").required();

	cli::Command& listCmd = app.command("list", "Print the table of contents of a .btp file.");
	listCmd.positional("file").help("Path to the .btp file.").required();

	cli::Command& unpackCmd = app.command("unpack", "Decompress all assets from a .btp file to disk.");
	unpackCmd.positional("file").help("Path to the .btp file.").required();
	unpackCmd.positional("output")
		.help("Directory to write decompressed assets into.")
		.required();

	// Maps a subcommand name to both its Command (for usage()/help()) and its
	// handler (for dispatch).
	const std::unordered_map<std::string, cli::Command*> commands = {
		{"pack", &packCmd},
		{"generate-manifest", &genManifestCmd},
		{"verify", &verifyCmd},
		{"list", &listCmd},
		{"unpack", &unpackCmd},
	};
	const std::unordered_map<std::string, int (*)(const cli::ParseResult&)> handlers = {
		{"pack", &cmdPack},
		{"generate-manifest", &cmdGenManifest},
		{"verify", &cmdVerify},
		{"list", &cmdList},
		{"unpack", &cmdUnpack},
	};

	auto result = app.parse(argc, argv);
	if (!result) {
		std::cerr << term::colorize("btpacker: error: ", term::Color::Red, stderr) << result.error().message << '\n';
		return 1;
	}

	// Walk down to whichever command level actually has usageRequested()/
	// helpRequested() set.
	const cli::Command* activeCommand = &app;
	const cli::ParseResult* activeResult = &*result;
	while (const cli::ParseResult* child = activeResult->subcommand()) {
		auto it = commands.find(std::string(child->command_name()));
		if (it == commands.end())
			break;

		activeCommand = it->second;
		activeResult = child;
	}

	if (result->usageRequested()) {
		std::cout << activeCommand->usage();
		return 0;
	}

	if (result->helpRequested()) {
		printCommandHelp(*activeCommand, *activeResult);

		if (activeCommand == &app && !activeResult->helpTopic())
			std::cout << '\n' << kSupplementaryHelp;

		return 0;
	}

	const cli::ParseResult* sub = result->subcommand();
	return handlers.at(std::string(sub->command_name()))(*sub);
}
