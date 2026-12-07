#include "runtime_internal.hpp"

namespace fincore {
using runtime_internal::canonical_operation;
using runtime_internal::digest_text;
using runtime_internal::runtime_map_digest;
using runtime_internal::validate_non_empty_keys;

namespace {

const double& require_number(const runtime_inputs& inputs,
                             const std::string& name) {
    const auto found = inputs.find(name);
    if (found == inputs.end()) {
        throw input_error{"missing runtime input: " + name};
    }
    const auto* value = std::get_if<double>(&found->second.data);
    if (value == nullptr) {
        throw input_error{"runtime input must be a number: " + name};
    }
    return *value;
}

const std::int64_t& require_integer(const runtime_inputs& inputs,
                                    const std::string& name) {
    const auto found = inputs.find(name);
    if (found == inputs.end()) {
        throw input_error{"missing runtime input: " + name};
    }
    const auto* value = std::get_if<std::int64_t>(&found->second.data);
    if (value == nullptr) {
        throw input_error{"runtime input must be an integer: " + name};
    }
    return *value;
}

std::optional<std::int64_t> optional_integer(const runtime_inputs& inputs,
                                             const std::string& name) {
    const auto found = inputs.find(name);
    if (found == inputs.end()) {
        return std::nullopt;
    }
    const auto* value = std::get_if<std::int64_t>(&found->second.data);
    if (value == nullptr) {
        throw input_error{"runtime input must be an integer: " + name};
    }
    return *value;
}

std::size_t to_non_negative_size(const std::int64_t value,
                                 const std::string& name) {
    if (value < 0) {
        throw input_error{"runtime input must be non-negative: " + name};
    }
    const auto unsigned_value = static_cast<std::uint64_t>(value);
    if (unsigned_value >
        static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max())) {
        throw input_error{"runtime input is too large: " + name};
    }
    return static_cast<std::size_t>(unsigned_value);
}

std::size_t require_non_negative_size(const runtime_inputs& inputs,
                                     const std::string& name) {
    return to_non_negative_size(require_integer(inputs, name), name);
}

std::optional<std::size_t> optional_non_negative_size(
    const runtime_inputs& inputs, const std::string& name) {
    const auto value = optional_integer(inputs, name);
    if (!value.has_value()) {
        return std::nullopt;
    }
    return to_non_negative_size(*value, name);
}

const dataframe& require_frame(const runtime_inputs& inputs,
                               const std::string& name) {
    const auto found = inputs.find(name);
    if (found == inputs.end()) {
        throw input_error{"missing runtime input: " + name};
    }
    const auto* value = std::get_if<dataframe>(&found->second.data);
    if (value == nullptr) {
        throw input_error{"runtime input must be a dataframe: " + name};
    }
    return *value;
}

const dataframe* optional_frame(const runtime_inputs& inputs,
                                const std::string& name) {
    const auto found = inputs.find(name);
    if (found == inputs.end()) {
        return nullptr;
    }
    const auto* value = std::get_if<dataframe>(&found->second.data);
    if (value == nullptr) {
        throw input_error{"runtime input must be a dataframe: " + name};
    }
    return value;
}

const risk_model_spec& require_risk_model_spec(const runtime_inputs& inputs,
                                              const std::string& name) {
    const auto found = inputs.find(name);
    if (found == inputs.end()) {
        throw input_error{"missing runtime input: " + name};
    }
    const auto* value = std::get_if<risk_model_spec>(&found->second.data);
    if (value == nullptr) {
        throw input_error{"runtime input must be a risk_model_spec: " + name};
    }
    return *value;
}

const walk_forward_var_result& require_walk_forward_result(
    const runtime_inputs& inputs, const std::string& name) {
    const auto found = inputs.find(name);
    if (found == inputs.end()) {
        throw input_error{"missing runtime input: " + name};
    }
    const auto* value =
        std::get_if<walk_forward_var_result>(&found->second.data);
    if (value == nullptr) {
        throw input_error{
            "runtime input must be a walk_forward_var_result: " + name};
    }
    return *value;
}

const risk_validation_report& require_risk_validation_report(
    const runtime_inputs& inputs, const std::string& name) {
    const auto found = inputs.find(name);
    if (found == inputs.end()) {
        throw input_error{"missing runtime input: " + name};
    }
    const auto* value =
        std::get_if<risk_validation_report>(&found->second.data);
    if (value == nullptr) {
        throw input_error{
            "runtime input must be a risk_validation_report: " + name};
    }
    return *value;
}

std::optional<std::string> optional_string(const runtime_inputs& inputs,
                                          const std::string& name) {
    const auto found = inputs.find(name);
    if (found == inputs.end()) {
        return std::nullopt;
    }
    const auto* value = std::get_if<std::string>(&found->second.data);
    if (value == nullptr) {
        throw input_error{"runtime input must be a string: " + name};
    }
    return *value;
}

std::span<const portfolio_transaction> optional_transactions(
    const runtime_inputs& inputs, const std::string& name) {
    const auto found = inputs.find(name);
    if (found == inputs.end()) {
        return {};
    }
    const auto* value =
        std::get_if<std::vector<portfolio_transaction>>(&found->second.data);
    if (value == nullptr) {
        throw input_error{
            "runtime input must be a vector of portfolio_transaction: " +
            name};
    }
    return *value;
}

constexpr std::string_view artifact_manifest_name =
    ".fincore-manifest.json";

bool path_entry_exists(const std::filesystem::path& path) {
    std::error_code error;
    const auto status = std::filesystem::symlink_status(path, error);
    if (error == std::errc::no_such_file_or_directory) {
        return false;
    }
    if (error) {
        throw std::filesystem::filesystem_error(
            "cannot inspect artifact path", path, error);
    }
    return status.type() != std::filesystem::file_type::not_found;
}

#if defined(_WIN32)
bool is_windows_reserved_component(const std::string& component) {
    auto stem = component.substr(0, component.find('.'));
    for (auto& character : stem) {
        if (character >= 'A' && character <= 'Z') {
            character = static_cast<char>(character - 'A' + 'a');
        }
    }
    if (stem == "con" || stem == "prn" || stem == "aux" || stem == "nul") {
        return true;
    }
    return stem.size() == 4 &&
           (stem.compare(0, 3, "com") == 0 ||
            stem.compare(0, 3, "lpt") == 0) &&
           stem[3] >= '1' && stem[3] <= '9';
}
#endif

std::filesystem::path validate_artifact_name(const std::string& name) {
    if (name.empty() || name.find('\0') != std::string::npos ||
        name.find('\\') != std::string::npos) {
        throw input_error{"artifact names must be non-empty relative paths"};
    }
    const std::filesystem::path path{name};
    if (path.is_absolute() || path.has_root_name() ||
        path.has_root_directory() || path.filename().empty()) {
        throw input_error{"artifact names must be non-empty relative paths"};
    }
    for (const auto& component : path) {
        if (component == ".." || component == ".") {
            throw input_error{"artifact names must not contain dot paths"};
        }
#if defined(_WIN32)
        const auto text = component.string();
        if (text.find(':') != std::string::npos ||
            (!text.empty() &&
             (text.back() == '.' || text.back() == ' ')) ||
            is_windows_reserved_component(text)) {
            throw input_error{"artifact names must be portable to Windows"};
        }
#endif
    }
    const auto normalized = path.lexically_normal();
    if (normalized.empty() || normalized == ".") {
        throw input_error{"artifact names must identify a file"};
    }
    return normalized;
}

bool is_mime_token_character(const unsigned char character) {
    return (character >= 'a' && character <= 'z') ||
           (character >= 'A' && character <= 'Z') ||
           (character >= '0' && character <= '9') ||
           character == '!' || character == '#' || character == '$' ||
           character == '%' || character == '&' || character == '\'' ||
           character == '*' || character == '+' || character == '-' ||
           character == '.' || character == '^' || character == '_' ||
           character == '`' || character == '|' || character == '~';
}

void validate_media_type(const std::string& media_type) {
    const auto slash = media_type.find('/');
    if (slash == std::string::npos || slash == 0U ||
        slash + 1U == media_type.size() ||
        media_type.find('/', slash + 1U) != std::string::npos ||
        !std::all_of(media_type.begin(), media_type.end(),
                     [](const unsigned char character) {
                         return character == '/' ||
                                is_mime_token_character(character);
                     })) {
        throw input_error{
            "artifact media types must be non-empty type/subtype tokens"};
    }
}

std::filesystem::path validate_output_directory(
    const std::filesystem::path& requested) {
    if (requested.empty()) {
        throw input_error{"artifact output directory must be non-empty"};
    }
    for (const auto& component : requested) {
        if (component == "..") {
            throw input_error{
                "artifact output directory must not contain parent paths"};
        }
    }
    const auto absolute =
        std::filesystem::absolute(requested).lexically_normal();
    const auto leaf = absolute.filename();
    if (leaf.empty() || leaf == "." || leaf == "..") {
        throw input_error{"artifact output directory must name a new directory"};
    }

    std::filesystem::path current = absolute.root_path();
    for (const auto& component : absolute.parent_path().relative_path()) {
        if (component.empty() || component == ".") {
            continue;
        }
        current /= component;
        if (!path_entry_exists(current)) {
            throw input_error{
                "artifact output directory parent must already exist"};
        }
        std::error_code error;
        const auto status = std::filesystem::symlink_status(current, error);
        if (error) {
            throw std::filesystem::filesystem_error(
                "cannot inspect artifact output parent", current, error);
        }
        if (std::filesystem::is_symlink(status)) {
            throw input_error{
                "artifact output directory must not have symlink parents"};
        }
        if (!std::filesystem::is_directory(status)) {
            throw input_error{
                "artifact output directory parent must be a directory"};
        }
    }
    return absolute;
}

std::string artifact_manifest(const artifact_bundle& bundle) {
    std::string output;
    detail::json_writer writer(output);
    writer.begin_object();
    writer.key("artifacts");
    writer.begin_array();
    for (const auto& entry : bundle.artifacts) {
        writer.value_string(entry.first);
    }
    writer.end_array();
    writer.key("files");
    writer.begin_array();
    for (const auto& entry : bundle.artifacts) {
        const auto descriptor = bundle.descriptors.find(entry.first);
        const artifact_descriptor defaults{};
        const auto& file_descriptor =
            descriptor == bundle.descriptors.end() ? defaults
                                                   : descriptor->second;
        if (entry.second.size() >
            static_cast<std::size_t>(std::numeric_limits<std::int64_t>::max())) {
            throw input_error{"artifact is too large to describe in manifest"};
        }
        writer.begin_object();
        writer.key("path");
        writer.value_string(entry.first);
        writer.key("media_type");
        writer.value_string(file_descriptor.media_type);
        writer.key("size_bytes");
        writer.value_integer(static_cast<std::int64_t>(entry.second.size()));
        writer.key("sha256");
        writer.value_string(digest_text(entry.second));
        writer.key("provenance");
        writer.begin_object();
        for (const auto& item : file_descriptor.provenance) {
            writer.key(item.first);
            writer.value_string(item.second);
        }
        writer.end_object();
        writer.end_object();
    }
    writer.end_array();
    writer.key("metadata");
    writer.begin_object();
    for (const auto& entry : bundle.metadata) {
        writer.key(entry.first);
        writer.value_string(entry.second);
    }
    writer.end_object();
    writer.key("schema_version");
    writer.value_integer(2);
    writer.end_object();
    output.push_back('\n');
    return output;
}

// The two platforms cannot express the same open: only POSIX can make the open call
// itself refuse a symlink, which is why the Windows branch checks the path
// separately, and the no-inherit flag exists only there because a child process
// would otherwise hold the handle. The chunk limit follows the narrowest write
// signature, the Windows one taking an unsigned length.
#if defined(_WIN32)
constexpr int exclusive_write_flags =
    _O_WRONLY | _O_CREAT | _O_EXCL | _O_BINARY | _O_NOINHERIT;
constexpr std::size_t max_write_chunk =
    std::numeric_limits<unsigned int>::max();

int open_exclusive(const std::filesystem::path& path) {
    return _wopen(path.c_str(), exclusive_write_flags,
                  _S_IREAD | _S_IWRITE);
}
int write_bytes(const int descriptor, const char* data,
                const std::size_t size) {
    return _write(descriptor, data, static_cast<unsigned int>(size));
}
int close_file(const int descriptor) { return _close(descriptor); }
int remove_file(const std::filesystem::path& path) {
    return _wunlink(path.c_str());
}
#else
constexpr int exclusive_write_flags =
    O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW;
constexpr std::size_t max_write_chunk =
    static_cast<std::size_t>(std::numeric_limits<ssize_t>::max());

int open_exclusive(const std::filesystem::path& path) {
    return ::open(path.c_str(), exclusive_write_flags, 0666);
}
ssize_t write_bytes(const int descriptor, const char* data,
                    const std::size_t size) {
    return ::write(descriptor, data, size);
}
int close_file(const int descriptor) { return ::close(descriptor); }
int remove_file(const std::filesystem::path& path) {
    return ::unlink(path.c_str());
}
#endif

void write_bundle_file(const std::filesystem::path& root,
                       const std::filesystem::path& canonical_root,
                       const std::filesystem::path& relative_path,
                       const std::string& bytes,
                       std::vector<std::filesystem::path>& created_paths) {
    const auto check_root = [&root, &canonical_root] {
        std::error_code error;
        const auto status = std::filesystem::symlink_status(root, error);
        if (error || std::filesystem::is_symlink(status) ||
            !std::filesystem::is_directory(status) ||
            std::filesystem::canonical(root) != canonical_root) {
            throw input_error{"artifact output directory changed during writing"};
        }
    };
    const auto within_root = [&canonical_root](
                                const std::filesystem::path& path) {
        const auto relative = path.lexically_relative(canonical_root);
        return !relative.empty() && !relative.is_absolute() &&
               (relative == "." || *relative.begin() != "..");
    };
    check_root();
    std::filesystem::path parent = root;
    for (const auto& component : relative_path.parent_path()) {
        parent /= component;
        if (path_entry_exists(parent)) {
            std::error_code error;
            const auto status = std::filesystem::symlink_status(parent, error);
            if (error) {
                throw std::filesystem::filesystem_error(
                    "cannot inspect artifact parent", parent, error);
            }
            if (std::filesystem::is_symlink(status)) {
                throw input_error{"artifact paths must not have symlink parents"};
            }
            if (!std::filesystem::is_directory(status)) {
                throw input_error{
                    "artifact path parent must be a directory"};
            }
        } else {
            if (!std::filesystem::create_directory(parent)) {
                throw std::runtime_error{
                    "could not create artifact parent directory"};
            }
            created_paths.push_back(parent);
        }
        const auto canonical_parent = std::filesystem::canonical(parent);
        if (!within_root(canonical_parent)) {
            throw input_error{"artifact parent path escapes output directory"};
        }
    }

    check_root();
    const auto canonical_parent = std::filesystem::canonical(parent);
    if (!within_root(canonical_parent)) {
        throw input_error{"artifact parent path escapes output directory"};
    }
    const auto destination = root / relative_path;
    if (path_entry_exists(destination)) {
        throw input_error{"refusing to overwrite an artifact path"};
    }
    int descriptor = open_exclusive(destination);
    if (descriptor < 0) {
        throw std::filesystem::filesystem_error(
            "could not create artifact exclusively", destination,
            std::error_code(errno, std::generic_category()));
    }
    try {
        created_paths.push_back(destination);
    } catch (...) {
        close_file(descriptor);
        remove_file(destination);
        throw;
    }

    try {
        std::size_t written = 0U;
        while (written < bytes.size()) {
            const auto chunk = std::min(bytes.size() - written,
                                        max_write_chunk);
            const auto count = write_bytes(descriptor, bytes.data() + written,
                                           chunk);
            if (count < 0) {
                if (errno == EINTR) {
                    continue;
                }
                throw std::system_error(errno, std::generic_category(),
                                        "could not write artifact bytes");
            }
            if (count == 0) {
                throw std::runtime_error{
                    "could not write complete artifact bytes"};
            }
            written += static_cast<std::size_t>(count);
        }
        const int close_status = close_file(descriptor);
        descriptor = -1;
        if (close_status != 0) {
            throw std::system_error(errno, std::generic_category(),
                                    "could not close artifact after writing");
        }
    } catch (...) {
        if (descriptor >= 0) {
            close_file(descriptor);
        }
        throw;
    }
}


}  // namespace

operation_catalog::operation_catalog(
    std::vector<operation_spec> operations,
    std::optional<std::string> extension_digest) {
    std::set<std::string> seen_ids;
    std::map<std::string, std::vector<std::optional<std::string>>>
        modes_by_capability;
    for (auto& spec : operations) {
        if (spec.operation_id.empty() || spec.capability_id.empty() ||
            spec.domain.empty() || spec.rng_policy.empty()) {
            throw input_error{
                "operation identifiers and rng_policy must be non-empty"};
        }
        if (!spec.callable) {
            throw input_error{"operation callable must be set"};
        }
        if (spec.semantic_mode.has_value() !=
            spec.mode_approval.has_value()) {
            throw input_error{
                "semantic_mode and mode_approval must be provided together"};
        }
        if (!seen_ids.insert(spec.operation_id).second) {
            throw input_error{
                "duplicate operation_id: " + spec.operation_id};
        }
        auto& previous_modes = modes_by_capability[spec.capability_id];
        if (!previous_modes.empty() &&
            (!spec.semantic_mode.has_value() ||
             std::any_of(previous_modes.begin(), previous_modes.end(),
                         [&spec](const auto& previous_mode) {
                             return !previous_mode.has_value() ||
                                    previous_mode == spec.semantic_mode;
                         }))) {
            throw input_error{
                "multiple operation IDs for one leaf capability require "
                "distinct semantic modes: " +
                spec.capability_id};
        }
        previous_modes.push_back(spec.semantic_mode);
    }
    std::stable_sort(operations.begin(), operations.end(),
                     [](const operation_spec& left,
                        const operation_spec& right) {
                         return left.operation_id < right.operation_id;
                     });
    operations_ = std::move(operations);
    for (std::size_t index = 0; index < operations_.size(); ++index) {
        by_id_[operations_[index].operation_id] = index;
    }
    std::string payload;
    for (const auto& spec : operations_) {
        payload += canonical_operation(spec) + "--\n";
    }
    if (extension_digest.has_value()) {
        payload += "extension_digest:" + *extension_digest + "--\n";
    }
    digest_ = digest_text(payload);
}

const operation_spec& operation_catalog::resolve(
    const std::string& operation_id) const {
    const auto found = by_id_.find(operation_id);
    if (found == by_id_.end()) {
        throw operation_resolution_error(operation_id);
    }
    return operations_[found->second];
}

std::vector<std::string> operation_catalog::operation_ids() const {
    std::vector<std::string> ids;
    ids.reserve(operations_.size());
    for (const auto& spec : operations_) {
        ids.push_back(spec.operation_id);
    }
    return ids;
}

operation_catalog operation_catalog::with_extensions(
    const extensions::extension_snapshot& snapshot,
    const std::map<std::string,
                   std::function<runtime_value(const runtime_inputs&)>>&
        callables) const {
    if (extension_snapshot_.has_value()) {
        throw input_error{
            "catalog is already bound to an extension snapshot"};
    }
    std::vector<operation_spec> merged = operations_;
    merged.reserve(operations_.size() + snapshot.operations().size());
    for (const auto& extension : snapshot.operations()) {
        const auto callable = callables.find(extension.operation_id);
        if (callable == callables.end() || !callable->second) {
            throw input_error{
                "missing callable for extension operation: " +
                extension.operation_id};
        }
        operation_spec spec;
        spec.operation_id = extension.operation_id;
        spec.capability_id = extension.capability_id;
        spec.domain = extension.domain;
        spec.callable = callable->second;
        spec.deterministic = extension.deterministic;
        spec.rng_policy = extension.rng_policy;
        spec.semantic_mode = extension.semantic_mode;
        spec.mode_approval = extension.mode_approval;
        spec.provenance = extension.provenance;
        if (!extension.implementation_fingerprint.empty()) {
            spec.provenance["kernel_symbol"] =
                extension.implementation_fingerprint;
        }
        merged.push_back(std::move(spec));
    }
    operation_catalog catalog{std::move(merged), snapshot.digest()};
    catalog.extension_snapshot_ = snapshot;
    return catalog;
}

operation_request::operation_request(std::string requested_operation_id,
                                     runtime_inputs requested_inputs,
                                     runtime_config requested_config)
    : operation_id(std::move(requested_operation_id)),
      inputs(std::move(requested_inputs)),
      config(std::move(requested_config)) {
    if (this->operation_id.empty()) {
        throw input_error{"operation_id must be a non-empty string"};
    }
    validate_non_empty_keys(this->inputs, "inputs");
    validate_non_empty_keys(this->config, "config");
    input_digest = runtime_map_digest("runtime_inputs", this->inputs);
    config_digest = runtime_map_digest("runtime_config", this->config);
}

execution_plan plan(const std::vector<operation_request>& requests,
                    const operation_catalog& catalog) {
    for (const auto& request : requests) {
        catalog.resolve(request.operation_id);
    }
    return {catalog.digest(), requests};
}

runtime_result run(const std::string& operation_id,
                   const runtime_inputs& inputs,
                   const runtime_config& config,
                   const operation_catalog& catalog) {
    const auto& spec = catalog.resolve(operation_id);
    const operation_request snapshot(operation_id, inputs, config);
    const runtime_value value = spec.callable(snapshot.inputs);
    runtime_result result;
    result.value = value;
    result.metadata = {
        {"operation_id", spec.operation_id},
        {"capability_id", spec.capability_id},
        {"domain", spec.domain},
        {"input_digest", snapshot.input_digest},
        {"config_digest", snapshot.config_digest},
        {"digest_version", "2"},
        {"catalog_digest", catalog.digest()},
        {"deterministic", spec.deterministic ? "true" : "false"},
        {"rng_policy", spec.rng_policy},
        {"config_recorded", snapshot.config.empty() ? "false" : "true"},
        {"cache", "disabled"}};
    return result;
}

std::vector<runtime_result> batch(const execution_plan& plan_value,
                                  const operation_catalog& catalog) {
    if (plan_value.catalog_digest != catalog.digest()) {
        throw input_error{
            "execution plan was created for another catalog snapshot"};
    }
    std::vector<runtime_result> results;
    results.reserve(plan_value.requests.size());
    for (const auto& request : plan_value.requests) {
        results.push_back(
            run(request.operation_id, request.inputs, request.config, catalog));
    }
    return results;
}

analysis_snapshot::analysis_snapshot(runtime_inputs inputs)
    : inputs_(std::move(inputs)) {
    digest_ = runtime_map_digest("runtime_inputs", inputs_);
}

analysis_session::analysis_session(const operation_catalog& catalog)
    : catalog_(catalog) {}

runtime_result analysis_session::run(const std::string& operation_id,
                                     const runtime_inputs& inputs,
                                     const runtime_config& config) {
    if (closed_) {
        throw std::runtime_error{"analysis session is closed"};
    }
    const auto& spec = catalog_.resolve(operation_id);
    const operation_request request(operation_id, inputs, config);
    const std::string key = operation_id + "|" + request.input_digest + "|" +
                            request.config_digest;
    if (spec.deterministic) {
        const auto cached = cache_.find(key);
        if (cached != cache_.end()) {
            runtime_result copy = cached->second;
            copy.metadata["cache"] = "hit";
            return copy;
        }
    }
    runtime_result result = fincore::run(operation_id, inputs, config, catalog_);
    if (!spec.deterministic) {
        return result;
    }
    result.metadata["cache"] = "miss";
    cache_.emplace(key, result);
    return result;
}

void analysis_session::clear() { cache_.clear(); }

void analysis_session::close() noexcept {
    cache_.clear();
    closed_ = true;
}

void artifact_bundle::add(std::string name, std::string bytes,
                          artifact_descriptor descriptor) {
    if (is_closed) {
        throw fincore_error{
            resource_lifecycle_error("artifact bundle is closed")};
    }
    if (name.empty()) {
        throw fincore_error{
            validation_error("artifact name must be a non-empty string")};
    }
    if (artifacts.find(name) != artifacts.end()) {
        throw fincore_error{
            validation_error("duplicate artifact name: " + name)};
    }
    artifacts.emplace(name, std::move(bytes));
    descriptors[name] = std::move(descriptor);
}

void write_artifact_bundle(const artifact_bundle& bundle,
                           const std::filesystem::path& output_directory) {
    if (bundle.closed()) {
        throw fincore_error{
            resource_lifecycle_error("artifact bundle is closed")};
    }
    std::map<std::string, std::filesystem::path> artifact_paths;
    std::set<std::filesystem::path> all_paths{
        std::filesystem::path(artifact_manifest_name)};
    for (const auto& entry : bundle.artifacts) {
        const auto relative_path = validate_artifact_name(entry.first);
        if (!all_paths.insert(relative_path).second) {
            throw input_error{"artifact path is reserved or duplicated"};
        }
        artifact_paths.emplace(entry.first, relative_path);
    }
    for (const auto& entry : bundle.descriptors) {
        if (bundle.artifacts.find(entry.first) == bundle.artifacts.end()) {
            throw input_error{
                "artifact descriptor must name an artifact in the bundle"};
        }
        validate_media_type(entry.second.media_type);
    }
    for (const auto& entry : artifact_paths) {
        auto parent = entry.second.parent_path();
        while (!parent.empty()) {
            if (all_paths.find(parent) != all_paths.end()) {
                throw input_error{
                    "artifact file path conflicts with another artifact"};
            }
            parent = parent.parent_path();
        }
    }

    const auto root = validate_output_directory(output_directory);
    if (path_entry_exists(root)) {
        throw input_error{"artifact output directory must not already exist"};
    }
    const auto manifest = artifact_manifest(bundle);
    std::vector<std::filesystem::path> created_paths;
    std::size_t capacity = bundle.artifacts.size() + 2U;
    for (const auto& entry : artifact_paths) {
        const auto parent = entry.second.parent_path();
        capacity += static_cast<std::size_t>(
            std::distance(parent.begin(), parent.end()));
    }
    created_paths.reserve(capacity);
    if (!std::filesystem::create_directory(root)) {
        throw input_error{"artifact output directory must not already exist"};
    }
    created_paths.push_back(root);
    try {
        const auto canonical_root = std::filesystem::canonical(root);
        for (const auto& entry : bundle.artifacts) {
            write_bundle_file(root, canonical_root,
                              artifact_paths.at(entry.first), entry.second,
                              created_paths);
        }
        write_bundle_file(root, canonical_root,
                          std::filesystem::path(artifact_manifest_name),
                          manifest, created_paths);
    } catch (...) {
        for (auto path = created_paths.rbegin();
             path != created_paths.rend(); ++path) {
            std::error_code error;
            std::filesystem::remove(*path, error);
        }
        throw;
    }
}

operation_catalog builtin_catalog() {
    std::vector<operation_spec> operations;
    const auto add = [&operations](std::string operation_id,
                                   std::string domain, std::string kernel,
                                   std::function<runtime_value(
                                       const runtime_inputs&)>
                                       callable) {
        operations.push_back(
            {operation_id, operation_id, domain, std::move(callable), true,
             "none", std::nullopt, std::nullopt,
             {{"owner", domain}, {"kernel_symbol", std::move(kernel)}}});
    };
    add("metrics.alpha_beta.alpha", "metrics", "alpha",
        [](const runtime_inputs& inputs) {
            return runtime_value(
                alpha(require_frame(inputs, "returns"),
                      require_frame(inputs, "benchmark")));
        });
    add("metrics.alpha_beta.beta", "metrics", "beta",
        [](const runtime_inputs& inputs) {
            return runtime_value(
                beta(require_frame(inputs, "returns"),
                     require_frame(inputs, "benchmark")));
        });
    add("metrics.drawdown.max_drawdown", "metrics", "max_drawdown",
        [](const runtime_inputs& inputs) {
            return runtime_value(
                max_drawdown(require_frame(inputs, "returns")));
        });
    add("metrics.ratios.calmar_ratio", "metrics", "calmar_ratio",
        [](const runtime_inputs& inputs) {
            return runtime_value(
                calmar_ratio(require_frame(inputs, "returns")));
        });
    add("metrics.ratios.information_ratio", "metrics", "information_ratio",
        [](const runtime_inputs& inputs) {
            return runtime_value(
                information_ratio(require_frame(inputs, "returns"),
                                  require_frame(inputs, "benchmark")));
        });
    add("metrics.ratios.mar_ratio", "metrics", "mar_ratio",
        [](const runtime_inputs& inputs) {
            return runtime_value(
                mar_ratio(require_frame(inputs, "returns")));
        });
    add("metrics.ratios.omega_ratio", "metrics", "omega_ratio",
        [](const runtime_inputs& inputs) {
            return runtime_value(
                omega_ratio(require_frame(inputs, "returns")));
        });
    add("metrics.ratios.sharpe_ratio", "metrics", "sharpe_ratio",
        [](const runtime_inputs& inputs) {
            return runtime_value(
                sharpe_ratio(require_frame(inputs, "returns")));
        });
    add("metrics.ratios.sortino_ratio", "metrics", "sortino_ratio",
        [](const runtime_inputs& inputs) {
            return runtime_value(
                sortino_ratio(require_frame(inputs, "returns")));
        });
    add("metrics.ratios.up_down_capture", "metrics", "up_down_capture",
        [](const runtime_inputs& inputs) {
            return runtime_value(
                up_down_capture(require_frame(inputs, "returns"),
                                require_frame(inputs, "benchmark")));
        });
    add("metrics.returns.cum_returns", "metrics", "cumulative_returns",
        [](const runtime_inputs& inputs) {
            return runtime_value(
                cumulative_returns(require_frame(inputs, "returns")));
        });
    add("metrics.returns.cum_returns_final", "metrics", "cumulative_return",
        [](const runtime_inputs& inputs) {
            return runtime_value(
                cumulative_return(require_frame(inputs, "returns")));
        });
    add("metrics.risk.annual_volatility", "metrics", "annual_volatility",
        [](const runtime_inputs& inputs) {
            return runtime_value(
                annual_volatility(require_frame(inputs, "returns")));
        });
    add("metrics.risk.conditional_value_at_risk", "metrics",
        "conditional_value_at_risk",
        [](const runtime_inputs& inputs) {
            return runtime_value(conditional_value_at_risk(
                require_frame(inputs, "returns")));
        });
    add("metrics.risk.tail_ratio", "metrics", "tail_ratio",
        [](const runtime_inputs& inputs) {
            return runtime_value(
                tail_ratio(require_frame(inputs, "returns")));
        });
    add("metrics.risk.tracking_error", "metrics", "tracking_error",
        [](const runtime_inputs& inputs) {
            return runtime_value(
                tracking_error(require_frame(inputs, "returns"),
                               require_frame(inputs, "benchmark")));
        });
    add("metrics.yearly.annual_return", "metrics", "annual_return",
        [](const runtime_inputs& inputs) {
            return runtime_value(
                annual_return(require_frame(inputs, "returns")));
        });
    add("risk.backtesting.kupiec_lr", "risk", "kupiec_lr",
        [](const runtime_inputs& inputs) {
            const auto observations =
                require_non_negative_size(inputs, "observations");
            const auto exceptions =
                require_non_negative_size(inputs, "exceptions");
            const double confidence =
                require_number(inputs, "confidence_level");
            return runtime_value(
                kupiec_lr(observations, exceptions, confidence));
        });
    add("risk.calibration.basel_traffic_light", "risk",
        "basel_traffic_light",
        [](const runtime_inputs& inputs) {
            const auto exceptions =
                require_non_negative_size(inputs, "exceptions");
            const auto observations =
                require_non_negative_size(inputs, "observations");
            const double confidence =
                require_number(inputs, "confidence_level");
            return runtime_value(
                basel_traffic_light(exceptions, observations, confidence));
        });
    add("risk.calibration.expected_exception_count", "risk",
        "expected_exception_count",
        [](const runtime_inputs& inputs) {
            const auto observations =
                require_non_negative_size(inputs, "observations");
            const double confidence =
                require_number(inputs, "confidence_level");
            return runtime_value(
                expected_exception_count(observations, confidence));
        });
    add("metrics.drawdown.max_drawdown_days", "metrics", "max_drawdown_days",
        [](const runtime_inputs& inputs) {
            return runtime_value(
                max_drawdown_days(require_frame(inputs, "returns")));
        });
    add("metrics.drawdown.max_drawdown_months", "metrics",
        "max_drawdown_months",
        [](const runtime_inputs& inputs) {
            return runtime_value(
                max_drawdown_months(require_frame(inputs, "returns")));
        });
    add("metrics.drawdown.max_drawdown_weeks", "metrics",
        "max_drawdown_weeks",
        [](const runtime_inputs& inputs) {
            return runtime_value(
                max_drawdown_weeks(require_frame(inputs, "returns")));
        });
    add("metrics.ratios.adjusted_sharpe_ratio", "metrics",
        "adjusted_sharpe_ratio",
        [](const runtime_inputs& inputs) {
            return runtime_value(
                adjusted_sharpe_ratio(require_frame(inputs, "returns")));
        });
    add("metrics.ratios.burke_ratio", "metrics", "burke_ratio",
        [](const runtime_inputs& inputs) {
            return runtime_value(
                burke_ratio(require_frame(inputs, "returns")));
        });
    add("metrics.ratios.conditional_sharpe_ratio", "metrics",
        "conditional_sharpe_ratio",
        [](const runtime_inputs& inputs) {
            return runtime_value(conditional_sharpe_ratio(
                require_frame(inputs, "returns")));
        });
    add("metrics.ratios.m_squared", "metrics", "m_squared",
        [](const runtime_inputs& inputs) {
            return runtime_value(
                m_squared(require_frame(inputs, "returns"),
                          require_frame(inputs, "benchmark")));
        });
    add("metrics.ratios.sterling_ratio", "metrics", "sterling_ratio",
        [](const runtime_inputs& inputs) {
            return runtime_value(
                sterling_ratio(require_frame(inputs, "returns")));
        });
    add("metrics.risk.beta_fragility_heuristic", "metrics",
        "beta_fragility_heuristic",
        [](const runtime_inputs& inputs) {
            return runtime_value(beta_fragility_heuristic(
                require_frame(inputs, "returns"),
                require_frame(inputs, "benchmark")));
        });
    add("metrics.risk.downside_risk", "metrics", "downside_risk",
        [](const runtime_inputs& inputs) {
            return runtime_value(
                downside_risk(require_frame(inputs, "returns")));
        });
    add("metrics.risk.residual_risk", "metrics", "residual_risk",
        [](const runtime_inputs& inputs) {
            return runtime_value(
                residual_risk(require_frame(inputs, "returns"),
                              require_frame(inputs, "benchmark")));
        });
    add("metrics.stats.hurst_exponent", "metrics", "hurst_exponent",
        [](const runtime_inputs& inputs) {
            return runtime_value(
                hurst_exponent(require_frame(inputs, "returns")));
        });
    add("metrics.stats.kurtosis", "metrics", "kurtosis",
        [](const runtime_inputs& inputs) {
            return runtime_value(
                kurtosis(require_frame(inputs, "returns")));
        });
    add("metrics.stats.loss_rate", "metrics", "loss_rate",
        [](const runtime_inputs& inputs) {
            return runtime_value(
                loss_rate(require_frame(inputs, "returns")));
        });
    add("metrics.stats.r_cubed_turtle", "metrics", "r_cubed_turtle",
        [](const runtime_inputs& inputs) {
            return runtime_value(
                r_cubed_turtle(require_frame(inputs, "returns")));
        });
    add("metrics.stats.skewness", "metrics", "skewness",
        [](const runtime_inputs& inputs) {
            return runtime_value(
                skewness(require_frame(inputs, "returns")));
        });
    add("metrics.stats.stutzer_index", "metrics", "stutzer_index",
        [](const runtime_inputs& inputs) {
            return runtime_value(
                stutzer_index(require_frame(inputs, "returns")));
        });
    add("metrics.stats.win_rate", "metrics", "win_rate",
        [](const runtime_inputs& inputs) {
            return runtime_value(
                win_rate(require_frame(inputs, "returns")));
        });
    add("metrics.rolling.roll_sharpe_ratio", "metrics", "roll_sharpe_ratio",
        [](const runtime_inputs& inputs) {
            const auto window =
                optional_non_negative_size(inputs, "window");
            return runtime_value(roll_sharpe_ratio(
                require_frame(inputs, "returns"),
                window.value_or(252U)));
        });
    add("metrics.rolling.roll_sortino_ratio", "metrics",
        "roll_sortino_ratio",
        [](const runtime_inputs& inputs) {
            const auto window =
                optional_non_negative_size(inputs, "window");
            return runtime_value(roll_sortino_ratio(
                require_frame(inputs, "returns"),
                window.value_or(252U)));
        });
    add("metrics.rolling.roll_max_drawdown", "metrics", "roll_max_drawdown",
        [](const runtime_inputs& inputs) {
            const auto window =
                optional_non_negative_size(inputs, "window");
            return runtime_value(roll_max_drawdown(
                require_frame(inputs, "returns"),
                window.value_or(252U)));
        });
    add("metrics.rolling.roll_annual_volatility", "metrics",
        "roll_annual_volatility",
        [](const runtime_inputs& inputs) {
            const auto window = require_non_negative_size(inputs, "window");
            return runtime_value(roll_annual_volatility(
                require_frame(inputs, "returns"), window));
        });
    add("metrics.rolling.roll_beta", "metrics", "roll_beta",
        [](const runtime_inputs& inputs) {
            const auto window =
                optional_non_negative_size(inputs, "window");
            return runtime_value(roll_beta(
                require_frame(inputs, "returns"),
                require_frame(inputs, "benchmark"),
                window.value_or(252U)));
        });
    add("metrics.rolling.rolling_beta", "metrics", "rolling_beta",
        [](const runtime_inputs& inputs) {
            const auto window =
                optional_non_negative_size(inputs, "rolling_window");
            return runtime_value(rolling_beta(
                require_frame(inputs, "returns"),
                require_frame(inputs, "benchmark"),
                window.value_or(126U)));
        });
    add("risk.diagnostics.walk_forward_var", "risk", "walk_forward_var",
        [](const runtime_inputs& inputs) {
            return runtime_value(walk_forward_var(
                require_frame(inputs, "returns"),
                require_risk_model_spec(inputs, "spec")));
        });
    add("risk.report.build_risk_validation_report", "risk",
        "build_risk_validation_report",
        [](const runtime_inputs& inputs) {
            return runtime_value(build_risk_validation_report(
                require_walk_forward_result(inputs, "result"),
                optional_string(inputs, "index_name")));
        });
    add("report.risk.build_risk_report", "report", "build_risk_report",
        [](const runtime_inputs& inputs) {
            const auto title = optional_string(inputs, "title");
            return runtime_value(build_risk_report(
                require_risk_validation_report(inputs, "report"),
                title.value_or("Risk Validation Report")));
        });
    add("report.portfolio.build_portfolio_report", "report",
        "build_portfolio_report",
        [](const runtime_inputs& inputs) {
            const auto title = optional_string(inputs, "title");
            const auto window =
                optional_non_negative_size(inputs, "rolling_window");
            return runtime_value(build_portfolio_report(
                require_frame(inputs, "returns"),
                optional_frame(inputs, "benchmark"),
                title.value_or("Portfolio Report"),
                optional_frame(inputs, "positions"), window.value_or(63U),
                optional_transactions(inputs, "transactions")));
        });
    const auto append = [&operations](std::vector<operation_spec> extra) {
        operations.insert(operations.end(),
                          std::make_move_iterator(extra.begin()),
                          std::make_move_iterator(extra.end()));
    };
    append(metrics_performance_operations());
    append(portfolio_risk_simulation_operations());
    append(attribution_factor_operations());
    return operation_catalog(std::move(operations));
}

}  // namespace fincore
