#include "metal.h"

#include <mutex>
#include <string.h>
#include <string>
#include <sys/stat.h>
#include <unordered_map>

namespace {

std::unordered_map<void *, std::string> unsaved;
std::string folder;
u64 loaded, compiled;

std::string file_of(const char *source) {
    if (folder.empty()) {
        folder = std::string(host_user_folder()) + "/metal";
        mkdir(folder.c_str(), 0755);
    }
    u64 a = 0xCBF29CE484222325ull, b = 0x9E3779B97F4A7C15ull;
    size_t size = strlen(source);
    for (size_t k = 0; k < size; ++k) a = (a ^ (u8)source[k]) * 0x100000001B3ull, b = (b ^ (u8)source[k]) * 0xBF58476D1CE4E5B9ull, b ^= b >> 31;
    char name[64];
    snprintf(name, sizeof name, "/%016llx%016llx.metallib", a, b);
    return folder + name;
}

void save(NSURL *from, id<MTLFunction> function) {
    auto entry = unsaved.find((__bridge void *)function);
    if (entry == unsaved.end()) return;
    [NSFileManager.defaultManager copyItemAtPath:from.path toPath:[NSString stringWithUTF8String:entry->second.c_str()] error:nil];
    unsaved.erase(entry);
}

NSURL *scratch(void) { return [NSURL fileURLWithPath:[NSString stringWithFormat:@"%s/new-%d.metallib", folder.c_str(), getpid()]]; }

}

id<MTLFunction> function_of(const char *source, MTLFunctionType type, const char *what) {
    std::string path = file_of(source);
    NSError *error = nil;
    struct stat about;
    if (!stat(path.c_str(), &about)) {
        id<MTLLibrary> library = [device newLibraryWithURL:[NSURL fileURLWithPath:[NSString stringWithUTF8String:path.c_str()]] error:&error];
        for (NSString *name in library.functionNames) {
            id<MTLFunction> function = [library newFunctionWithName:name];
            if (function.functionType == type) return ++loaded, function;
        }
    }
    MTLCompileOptions *how = [MTLCompileOptions new];
    how.languageVersion = MTLLanguageVersion3_1;
    how.mathMode = MTLMathModeSafe;
    id<MTLLibrary> library = [device newLibraryWithSource:[NSString stringWithUTF8String:source] options:how error:&error];
    if (!library) return say("Metal refused %s: %.600s", what, error.localizedDescription.UTF8String), nil;
    ++compiled;
    id<MTLFunction> function = [library newFunctionWithName:@"main0"];
    unsaved[(__bridge_retained void *)function] = path;
    return function;
}

void library_save(MTLComputePipelineDescriptor *about) {
    if (!unsaved.count((__bridge void *)about.computeFunction)) return;
    id<MTLBinaryArchive> archive = [device newBinaryArchiveWithDescriptor:[MTLBinaryArchiveDescriptor new] error:nil];
    if (![archive addComputePipelineFunctionsWithDescriptor:about error:nil] || ![archive serializeToURL:scratch() error:nil]) return;
    save(scratch(), about.computeFunction);
    [NSFileManager.defaultManager removeItemAtURL:scratch() error:nil];
}

void library_save(MTLRenderPipelineDescriptor *about) {
    if (!unsaved.count((__bridge void *)about.vertexFunction) && !unsaved.count((__bridge void *)about.fragmentFunction)) return;
    id<MTLBinaryArchive> archive = [device newBinaryArchiveWithDescriptor:[MTLBinaryArchiveDescriptor new] error:nil];
    if (![archive addRenderPipelineFunctionsWithDescriptor:about error:nil] || ![archive serializeToURL:scratch() error:nil]) return;
    save(scratch(), about.vertexFunction);
    if (about.fragmentFunction) save(scratch(), about.fragmentFunction);
    [NSFileManager.defaultManager removeItemAtURL:scratch() error:nil];
}

void library_print(void) { say("Metal libraries: %llu read from disk, %llu compiled, %zu not saved yet", loaded, compiled, unsaved.size()); }
