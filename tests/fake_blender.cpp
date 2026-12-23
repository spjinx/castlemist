// Stand in for Blender on both the model and NPC command lines. The .glb stem
// selects how far the binary writer gets and whether the process exits cleanly.
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

int main(int argc, char** argv) {
    // What castlemist_vrchat.py says as it goes (ripper::read_blender_line).
    std::cout << "Blender 4.5\nCM_STEP textures\nCM_STEP blend\nCM_STEP clips\n"
                 "CM_COUNT 1 2 animations\n" << std::flush;
    for (int i = 1; i < argc; ++i) {
        std::filesystem::path file(argv[i]);
        if (file.extension() != ".glb") continue;
        const auto mode = file.stem();
        if (mode == "missing") continue;
        std::ofstream out(file.replace_extension(".fbx"), std::ios::binary);
        if (mode == "empty") continue;
        if (mode == "invalid") out << "garbage";
        else out.write("Kaydara FBX Binary  \0\x1a\0", 23);
        if (mode == "crash") return 7;
        if (mode == "truncated") continue;
        out << std::string(256, '\0');
        out.write("\xf8\x5a\x8c\x6a\xde\xf5\xd9\x7e\xec\xe9\x0c\xe3\x75\x8f\x29\x0b", 16);
    }
    return 0;
}
