/// @file
/// @brief The words and the table of a model's places (castlemist/world/prop_places.h).

#include "test_framework.h"

#include "castlemist/world/prop_places.h"

#include <cmath>
#include <string>

namespace w = castlemist::world;

CM_TEST(prop_places, a_turn_in_words) {
    const float half = 3.14159265f;
    CHECK_EQ(w::turn_text({0, 0, 0}), std::string("0\xC2\xB0"));
    CHECK_EQ(w::turn_text({0, 0, half / 2}), std::string("90\xC2\xB0"));
    CHECK_EQ(w::turn_text({0, 0, -half / 2}), std::string("270\xC2\xB0"));
    CHECK_EQ(w::turn_text({0, 0, -0.001f}), std::string("0\xC2\xB0"));   // not 360
    CHECK_EQ(w::turn_text({2 * half, 0, 5 * half}), std::string("180\xC2\xB0"));
    CHECK_EQ(w::turn_text({0.2f, 0, half}), std::string("180\xC2\xB0, tilted"));
    CHECK_EQ(w::turn_text({0, NAN, 0}), std::string());
}

CM_TEST(prop_places, a_table_for_a_spreadsheet) {
    w::PropPlaceRow a;
    a.map_file = 192711;
    a.map_ids = "15, 1177";
    a.map_name = "The \"Old\" Road";
    a.place = {3, 84658, {1.5f, -200, -0.0f}, {0, 0, -3.14159265f / 2}, 0.75f, "Halloween", "open"};
    w::PropPlaceRow b = a;
    b.map_ids = "15";
    b.map_name = "Queensdale";
    b.place.turn = {0, 0, 0.5f};
    b.place.state.clear();
    b.place.clip.clear();
    const std::string got = w::prop_places_csv(std::vector{a, b});
    CHECK_EQ(got, std::string("\xEF\xBB\xBF"
                              "Map number,Map,Map file,Model file,X,Y,Z,Turn X,Turn Y,Turn Z,Size,When,Clip\r\n"
                              "\"15, 1177\",\"The \"\"Old\"\" Road\",192711,84658,1.5,-200,0,0,0,270,0.75,Halloween,open\r\n"
                              "15,Queensdale,192711,84658,1.5,-200,0,0,0,28.65,0.75,,\r\n"));
}
