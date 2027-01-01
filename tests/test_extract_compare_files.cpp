// What two models or two textures have in common, and the words for it
// (castlemist/extract/model_compare.h, picture_diff.h, compare_files.h), on made-up data.

#include "test_framework.h"

#include "castlemist/extract/compare_files.h"

#include <string>
#include <vector>

using namespace castlemist::extract;

namespace {

ModelFacts model() {
    ModelFacts f;
    f.meshes = 3, f.vertices = 300, f.triangles = 100, f.materials = 2;
    f.shapes = {{11, 50}, {12, 30}, {13, 20}};
    f.bones = {"root", "spine", "head"};
    f.clips = {"idle", "walk"};
    f.textures = {100, 200};
    return f;
}

ComparePicture picture(int w, int h, uint8_t value, const char* format = "DXT5") {
    ComparePicture p;
    p.width = w, p.height = h, p.mips = 4, p.format = format;
    p.rgba = std::make_shared<const std::vector<uint8_t>>(static_cast<size_t>(w) * h * 4, value);
    return p;
}

std::string words(const ComparePicture& a, const ComparePicture& b) { return picture_words(a, b, compare_pictures(a, b)); }

} // namespace

CM_TEST(compare_files, models_in_words) {
    const ModelFacts a = model();
    ModelFacts b = a;
    CHECK_EQ(model_words(compare_models(a, b)), std::string("Same meshes, textures, bones and clips. Only details in the file differ"));
    b.textures = {100, 300};
    CHECK_EQ(model_words(compare_models(a, b)), std::string("Same meshes, other textures"));
    b.clips = {"idle", "run"};
    b.bones.push_back("tail");
    CHECK_EQ(model_words(compare_models(a, b)), std::string("Same meshes, other textures, bones and clips"));
    b = a;
    b.shapes[2].hash = 99;
    CHECK_EQ(model_words(compare_models(a, b)), std::string("Only 2 meshes are the same"));
    b.shapes = {{1, 1}, {2, 1}, {3, 1}};
    CHECK_EQ(model_words(compare_models(a, b)), std::string("Different meshes, same textures, bones and clips"));
    b.vertices = 200;
    b.shapes = a.shapes;
    CHECK_EQ(model_words(compare_models(a, b)), std::string("Same shape, stored in another way"));
}

CM_TEST(compare_files, one_sided_things_come_first) {
    const ModelFacts a = model();
    ModelFacts b = a;
    b.clips = {"walk", "attack", "walk"};
    b.textures = {200, 300};
    const ModelCompare c = compare_models(a, b);
    CHECK_EQ(c.clips.size(), size_t{3});
    CHECK_EQ(c.clips[0].name, std::string("idle"));
    CHECK(c.clips[0].left && !c.clips[0].right);
    CHECK_EQ(c.clips[1].name, std::string("attack"));
    CHECK_EQ(c.clips[2].name, std::string("walk"));
    CHECK_EQ(one_sided(c.clips), size_t{2});
    CHECK_EQ(c.textures[0].file_id, uint32_t{100});
    CHECK_EQ(c.textures[1].file_id, uint32_t{300});
    CHECK_EQ(one_sided(c.bones), size_t{0});
}

CM_TEST(compare_files, pictures_in_words) {
    const ComparePicture a = picture(64, 32, 100);
    CHECK_EQ(words(a, picture(64, 32, 100, "DXT1")), std::string("Same picture, other format"));
    CHECK_EQ(words(a, picture(32, 16, 100)), std::string("Same picture, other size"));
    CHECK_EQ(words(a, picture(32, 16, 100, "DXT1")), std::string("Same picture, other size and other format"));
    CHECK_EQ(words(a, picture(32, 16, 101)), std::string("Looks the same, other size"));
    CHECK_EQ(words(a, a), std::string("Same picture, other bytes in the file"));
    CHECK_EQ(words(a, picture(64, 32, 200)), std::string("100% of the pixels differ"));

    auto rgba = *a.rgba;
    rgba[3] = 0, rgba[7] = 9;
    ComparePicture b = a;
    b.rgba = std::make_shared<const std::vector<uint8_t>>(rgba);
    PictureDiff d = compare_pictures(a, b);
    CHECK_EQ(d.differ, uint64_t{2});
    CHECK_EQ(d.most, 100);
    CHECK_EQ(picture_words(a, b, d), std::string("Same colors, other alpha"));
    rgba = *a.rgba;
    for (size_t i = 0; i < 32; ++i) rgba[i * 4] = 250;
    b.rgba = std::make_shared<const std::vector<uint8_t>>(rgba);
    CHECK_EQ(words(a, b), std::string("1.6% of the pixels differ, same alpha"));

    d = compare_pictures(a, picture(16, 64, 100));   // the smaller of each side
    CHECK_EQ(d.width, 16);
    CHECK_EQ(d.height, 32);
    CHECK_EQ(compare_pictures(a, ComparePicture{}).width, 0);
}

CM_TEST(compare_files, a_smaller_picture_is_the_average) {
    std::vector<uint8_t> four(4 * 2 * 4);
    for (size_t i = 0; i < four.size(); ++i) four[i] = static_cast<uint8_t>(i / 4 * 10);
    const std::vector<uint8_t> two = shrink(four, 4, 2, 2, 1);
    CHECK_EQ(two.size(), size_t{8});
    CHECK_EQ(int(two[0]), (0 + 10 + 40 + 50) / 4);
    CHECK_EQ(int(two[4]), (20 + 30 + 60 + 70) / 4);
    CHECK(shrink(four, 4, 2, 4, 2) == four);
}

CM_TEST(compare_files, bytes_and_fields_in_words) {
    ByteCompare b;
    b.same = true;
    CHECK_EQ(byte_words(b), std::string("Same bytes"));
    b = {};
    b.changes.resize(2);
    b.differ = 5, b.only_right = 1037;
    CHECK_EQ(byte_words(b), std::string("2 places differ: 5 bytes changed, 1,037 only on the right"));
    b.changes.resize(1);
    b.differ = 0, b.only_right = 0, b.only_left = 1;
    CHECK_EQ(byte_words(b), std::string("1 place differs: 1 byte only on the left"));

    StructCompare s;
    s.root.fields = 214, s.root.differ = 3;
    CHECK_EQ(field_words(s), std::string("3 of 214 fields differ"));
    s.root.differ = 1;
    CHECK_EQ(field_words(s), std::string("1 of 214 fields differs"));
    s.unknown = 1;
    CHECK_EQ(field_words(s), std::string("1 part differs, but its fields are not known. See Bytes"));
    s.root.differ = 4;   // one of them is such a part: the others say enough
    CHECK_EQ(field_words(s), std::string("4 of 214 fields differ"));
    s.unknown = 0, s.root.differ = 0;
    s.bytes_differ = true;
    CHECK_EQ(field_words(s), std::string("Same fields, other bytes between them"));
    CHECK_EQ(size_words(1), std::string("1 byte"));
    CHECK_EQ(size_words(1234), std::string("1,234 bytes"));
    CHECK_EQ(size_words(2 * 1024 * 1024), std::string("2.0 MB"));
}

CM_TEST(compare_files, what_a_pair_is_looked_at_as) {
    CompareSide a, b;
    a.base_id = 1, b.base_id = 2;
    a.label = b.label = "Text";
    a.bytes = std::make_shared<const std::vector<uint8_t>>(10, uint8_t{1});
    b.bytes = std::make_shared<const std::vector<uint8_t>>(11, uint8_t{1});
    FileCompare c = compare_sides(a, b);
    CHECK(c.same_kind && c.view == CompareView::Bytes && c.words.empty());
    b.view = CompareView::Picture;
    b.label = "Texture";
    b.picture = picture(4, 4, 1);
    c = compare_sides(a, b);
    CHECK(!c.same_kind && c.view == CompareView::Bytes && !c.fields);
    CHECK_EQ(c.words, std::string("Two kinds of file: Text and Texture"));
    a.view = CompareView::Picture;
    a.picture = picture(4, 4, 1, "BC5");
    a.bytes = b.bytes;
    c = compare_sides(a, b);
    CHECK(c.same_bytes && c.view == CompareView::Picture);
    CHECK_EQ(c.words, std::string("Same bytes"));
    b.base_id = 1;
    CHECK_EQ(compare_sides(a, b).words, std::string("Both sides are the same file"));
}
