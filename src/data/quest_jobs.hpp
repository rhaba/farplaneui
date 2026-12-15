// Hand-written. The generated quest catalog has no job field.
// These quests can be started only on that main job (Ashita job id: 1 WAR ... 22 RUN).
// A subjob does not qualify. Job-unlock quests are not listed: you start those before you have the job.
// Artifact armor, the Borghertz hands line, and Unlocking a Myth are listed. Keep this sorted by quest id.
#pragma once

namespace farplaneui::data
{
    struct QuestJob
    {
        int id, job;
    };

    inline constexpr QuestJob kQuestJobs[] = {
        // San d'Oria: RDM, WHM, PLD, DRG artifact
        {84, 5},
        {85, 5},
        {86, 5},
        {87, 3},
        {88, 3},
        {89, 3},
        {90, 7},
        {91, 7},
        {92, 7},
        {94, 14},
        {95, 14},
        {96, 14},
        // Bastok: MNK, WAR, DRK artifact
        {1051, 2},
        {1052, 2},
        {1053, 2},
        {1054, 1},
        {1055, 1},
        {1056, 1},
        {1057, 8},
        {1058, 8},
        {1059, 8},
        // Windurst: BLM, THF, RNG, SMN artifact
        {2066, 4},
        {2067, 4},
        {2068, 4},
        {2069, 6},
        {2070, 6},
        {2071, 6},
        {2072, 11},
        {2073, 11},
        {2074, 11},
        {2081, 15},
        {2082, 15},
        {2083, 15},
        // Jeuno: Borghertz's hands, then BST and BRD artifact
        {3044, 1},
        {3045, 2},
        {3046, 3},
        {3047, 4},
        {3048, 5},
        {3049, 6},
        {3050, 7},
        {3051, 8},
        {3052, 9},
        {3053, 10},
        {3054, 11},
        {3055, 12},
        {3056, 13},
        {3057, 14},
        {3058, 15},
        {3059, 9},
        {3060, 9},
        {3061, 9},
        {3062, 9},
        {3063, 10},
        {3064, 10},
        {3065, 10},
        // Unlocking a Myth (WAR through SCH)
        {3102, 1},
        {3103, 2},
        {3104, 3},
        {3105, 4},
        {3106, 5},
        {3107, 6},
        {3108, 7},
        {3109, 8},
        {3110, 9},
        {3111, 10},
        {3112, 11},
        {3113, 12},
        {3114, 13},
        {3115, 14},
        {3116, 15},
        {3117, 16},
        {3118, 17},
        {3119, 18},
        {3120, 19},
        {3121, 20},
        // Outlands: SAM and NIN artifact
        {5140, 12},
        {5141, 12},
        {5142, 12},
        {5143, 13},
        {5144, 13},
        {5145, 13},
        // Aht Urhgan: BLU, COR, PUP artifact
        {6021, 16},
        {6022, 16},
        {6023, 16},
        {6024, 17},
        {6025, 17},
        {6026, 17},
        {6027, 18},
        {6028, 18},
        {6029, 18},
    };
} // namespace farplaneui::data
