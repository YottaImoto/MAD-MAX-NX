#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SETTINGS(X) \
    X(GAME, GAME_LANGUAGE, TEXT, "auto", "Language the game is told: auto takes the one of the console, or a PS4 number: 1 English, 8 Russian") \
    X(GAME, LOADING_MS, NUMBER, "0", "Milliseconds a frame may spend on loading behind a loading screen, for games that can use it; 0 one step a frame") \
    X(GAME, BUTTONS, TEXT, "nintendo", "nintendo: A confirms, B goes back, the game shows the buttons of the console; ps4: every button by its place, the signs of the PS4") \
    X(GAME, RUMBLE, NUMBER, "2", "Strength of the vibration: 0 off, 1 weak, 2 medium, 3 strong") \
    X(GAME, GYRO, SWITCH, "1", "Aim by turning the console or the controller while the aim button is held") \
    X(GAME, GYRO_SPEED, NUMBER, "2", "How far the aim follows the turn: 1 low, 2 medium, 3 high") \
    X(GAME, SHAKE_BUTTON, TEXT, "none", "Button that shakes the controller as well, for games that ask for a shake: r3, l3, touch, none") \
    X(GAME, MENU, SWITCH, "1", "Settings over the game on L + R + Minus") \
    X(GAME, MENU_COLOR, TEXT, "gold", "Accent colour of the port menu: gold, green, blue, yellow, red, purple, pink, orange, white") \
    X(GAME, MENU_OPACITY, NUMBER, "85", "Background opacity of the port menu in percent: 0 to 100") \
    X(GAME, SHORT_MENU, SWITCH, "1", "Leave out of the menu of the game what cannot work here, for games that can; after a restart") \
    X(PICTURE, FRAME_LIMIT, NUMBER, "60", "Most frames a second on the screen: 60, 30") \
    X(PICTURE, SCENE_HEIGHT, NUMBER, "504", "Lines of the scene under signs and menus of 720 lines, for games that can change it: 720, 648, 576, 540, 504, 432") \
    X(PICTURE, SHADOWS, NUMBER, "3", "Shadows, for games that gather them into steps: 3 as on the PS4, 2, 1 the lightest") \
    X(PICTURE, DENSITY, NUMBER, "2", "Small things far away and passers-by, for games that gather settings into steps: 2 as on the PS4, 1 fewer") \
    X(PICTURE, DETAILS, NUMBER, "3", "Hair, cloth, feet and textures at an angle, for games that gather them into steps: 3 as on the PS4, 2, 1 the lightest") \
    X(PICTURE, UPSCALER, NUMBER, "3", "How a scene smaller than the screen is stretched to it: 0 softly, 1 FSR without sharpening, 2 FSR, 3 MAKO") \
    X(PICTURE, ANTIALIASING, NUMBER, "1", "How the edges of the scene are smoothed, for games that can change it: 0 not at all, 1 as on the PS4, 2 SMAA") \
    X(PICTURE, FRAME_GENERATION, NUMBER, "0", "Switch: put a made picture between every two of the game with the shaders in config/lsfg on the card, for games stretched under their signs: 0 off, 1 performance, 2 quality, heavier for the GPU; needs a restart") \
    X(PICTURE, MOTION_BLUR, SWITCH, "1", "Smear what moves fast, for games that can leave it out") \
    X(SYSTEM, GAME_DATA, TEXT, "", "Folder with the game's files, its usual place when empty") \
    X(SYSTEM, GAME_USER, TEXT, "", "Folder for saves and caches, its usual place when empty") \
    X(SYSTEM, SMALL_FILE_CACHE, SWITCH, "1", "Let the game keep less of the files it read, for games that keep more than they need") \
    X(SYSTEM, PACKED_EDITS, SWITCH, "1", "Replace the words listed in edits.bin while reading the packed archives, for smaller textures") \
    X(SYSTEM, DIRECT_MB, NUMBER, "4608", "Direct memory the game sees") \
    X(SYSTEM, FLEXIBLE_MB, NUMBER, "448", "Flexible memory the game sees") \
    X(SYSTEM, MAIN_STACK_KB, NUMBER, "2048", "Stack of the game's main thread") \
    X(SYSTEM, THREAD_STACK_KB, NUMBER, "256", "Second stack of every thread of the game, for the translated code itself") \
    X(SYSTEM, FIBER_STACK_KB, NUMBER, "128", "The same stack of every fiber") \
    X(SYSTEM, LARGE_PAGES, SWITCH, "1", "Switch: move the program itself to pages of 2 MB when it starts") \
    X(SYSTEM, CORES, NUMBER, "0", "Switch: cores for the game, 0 takes every core the process has") \
    X(SYSTEM, BATCH_MS, NUMBER, "1", "Switch: how many milliseconds of commands gather before they leave for the GPU") \
    X(SYSTEM, BATCHES_AHEAD, NUMBER, "3", "Switch: commands leave before the end of a frame only while the GPU has fewer batches than this, 0 always") \
    X(SYSTEM, RENDER_THREADS, NUMBER, "2", "Switch: 1 records GPU commands on the thread that decodes them") \
    X(SYSTEM, RECORDER_KB, NUMBER, "4096", "Switch: room for the commands on their way to the thread that records them, a power of two") \
    X(SYSTEM, RECORDER_WAKE_KB, NUMBER, "64", "Switch: how many commands gather before that thread is woken for them") \
    X(SYSTEM, FETCH_AHEAD, SWITCH, "1", "Switch: ask the memory for the pictures and the shader of a draw before they are needed") \
    X(SYSTEM, FAST_COMPUTE, SWITCH, "1", "Switch: read the buffers of compute shaders sixteen bytes at a time and split their groups") \
    X(SYSTEM, FAST_PIXELS, SWITCH, "1", "Switch: use the second, faster code of pixel shaders, with small tables of game memory in constants") \
    X(SYSTEM, SHADERS_KEPT, NUMBER, "3000", "Switch: with more shaders than this in memory those unused for shaders_idle frames leave it, the oldest first, 0 keeps them all") \
    X(SYSTEM, FAST_SOUND, SWITCH, "1", "Decode the sound of the game with vector instructions, one sample in ten thousand differs by one") \
    X(SYSTEM, LOCK_LOOKS_NS, NUMBER, "3000", "How long a thread looks at a busy lock before it sleeps, for the locks the game asks to look first, 0 sleeps at once") \
    X(SYSTEM, IDLE_SLEEP, SWITCH, "1", "Let the threads of the game sleep until there is work instead of looking for it again and again, for games that say when it comes") \
    X(SYSTEM, SOUND_KEPT_MB, NUMBER, "32", "Decoded sound kept for the next time the game plays the same, 0 decodes everything again") \
    X(SYSTEM, READY_SOUNDS, SWITCH, "1", "Take the background of a place already decoded from ready-sounds.bin in the folder of the game, when it is there") \
    X(SYSTEM, KEEP_OWNERS, SWITCH, "1", "Keep whom a job works for beside the job instead of in a table all threads lock, for games that keep such a table") \
    X(SYSTEM, FAST_MOVIES, SWITCH, "1", "Switch: the video unit plays the movies, off leaves them to the processor") \
    X(SYSTEM, MOVIE_SUMS, SWITCH, "1", "Write a sum of every picture of a movie to the journal and compare it with what goes to the screen") \
    X(SYSTEM, SMOOTH_MOVIES, SWITCH, "1", "Keep the step of a movie even and catch up with its sound where little moves, for games that choose its pictures by the sound") \
    X(SYSTEM, SHADERS_IDLE, NUMBER, "1800", "Switch: how many frames a shader is unused before it may leave memory") \
    X(SYSTEM, LIGHT_CACHE, SWITCH, "1", "Switch: write the processor cache back without dropping it, and only the first megabyte of a buffer without an end") \
    X(SYSTEM, LIGHT_WAITS, SWITCH, "1", "Switch: stop the whole GPU only for the arguments of indirect calls") \
    X(SYSTEM, SCREEN_LEADS, SWITCH, "1", "Switch: change the picture when the screen refreshes, not by a clock of our own, and hold it for two refreshes under a limit of 30") \
    X(SYSTEM, SKIP_FAR, SWITCH, "1", "Leave out depth quads at the far end, which cannot change anything") \
    X(SYSTEM, STORE_COUNTERS, SWITCH, "1", "Carry the counters the GPU of the PS4 keeps in its own memory to and from the memory of the game") \
    X(SYSTEM, COUNT_PIXELS, SWITCH, "1", "Tell the game how many pixels passed the depth test when it asks") \
    X(SYSTEM, CLEAN_ONCE, SWITCH, "1", "Switch: write the processor cache back once a frame where the level lies and never where the GPU itself bent a mesh") \
    X(SYSTEM, SHORT_COPIES, SWITCH, "1", "Switch: put the small pieces a shader of the game only copies straight into the commands of the GPU") \
    X(SYSTEM, REST_PICTURES, SWITCH, "1", "Switch: look every fourth frame whether the game changed a picture it draws all the time and never changed before") \
    X(SYSTEM, SKIP_FILLS, SWITCH, "1", "Leave out fills of the compression tables of the PS4 GPU when they change nothing") \
    X(SYSTEM, SKIP_LAST_COPY, SWITCH, "1", "Switch: show the finished picture itself instead of the copy the game makes of it for the screen") \
    X(SYSTEM, SWAP_COPIES, SWITCH, "1", "Switch: hand a picture over to its copy instead of copying it when the game draws over the first one right after") \
    X(SYSTEM, LEND_DEPTH, SWITCH, "1", "Switch: read the depth itself instead of copying the copy of it while nothing changes it") \
    X(SYSTEM, STILL_LAMPS, SWITCH, "1", "Keep what stands still in the shadow maps of lamps from frame to frame and draw only what moves") \
    X(SYSTEM, SHARP_SIGNS, SWITCH, "1", "Draw signs and menus in 720 lines over the scene, off draws them into the scene and stretches both, for games that can change it") \
    X(SYSTEM, PLAIN_SHADOWS, SWITCH, "1", "Read textures without anisotropic filtering while drawing shadow maps") \
    X(SYSTEM, LATE_SKINNING, SWITCH, "1", "Leave the meshes nobody draws unbent until somebody draws them") \
    X(SYSTEM, LATE_SOONER, SWITCH, "1", "Leave a mesh unbent after four frames without a draw instead of sixty") \
    X(SYSTEM, JOINED_DEPTH, SWITCH, "1", "Draw the depth of solid things together with their normals instead of in a pass before them, for games that draw them three times") \
    X(SYSTEM, JOINED_PEOPLE, SWITCH, "1", "Do the same with people and things that move, with joined_depth") \
    X(SYSTEM, FAST_LIGHT, SWITCH, "1", "Look for the lamps around a person four at a time, for games that try them one by one") \
    X(SYSTEM, FAST_CONSTANTS, SWITCH, "1", "Fill the constants of the draws with plain copies, for games that copy them word by word") \
    X(SYSTEM, SKIP_UNSEEN, SWITCH, "1", "Leave the people and things nobody draws unprepared, for games that prepare them all") \
    X(SYSTEM, SHORT_LISTS, SWITCH, "1", "Let the passes of the camera go only through the people and things that are prepared, with skip_unseen") \
    X(SYSTEM, FAST_JOINTS, SWITCH, "1", "Turn the joints of people into places with a function of our own, the numbers are the same") \
    X(SYSTEM, STEADY_CLOTH, SWITCH, "1", "Move cloth and hair by an even time so that they do not tremble while the length of a frame wavers, for games that split it into steps") \
    X(SYSTEM, LATE_DUST, SWITCH, "1", "Move the smoke and sparks nobody sees in every fourth frame only") \
    X(SYSTEM, LATE_GROUND, SWITCH, "1", "Let a passer-by look for the ground under the feet in every third frame only, for games that ask in every one") \
    X(SYSTEM, QUIET_CROWD, SWITCH, "1", "Start no sound for the steps of passers-by further than 20 metres and for their clothes further than 10, for games that start all of them") \
    X(SYSTEM, LATE_MUFFLING, SWITCH, "1", "Ask in every second frame only which walls muffle the sounds, for games that ask in every one") \
    X(SYSTEM, LATE_UNSEEN, SWITCH, "1", "Give the passers-by nobody sees a new pose in every second frame only, for games that can wait") \
    X(SYSTEM, LIGHT_GATE, SWITCH, "1", "Ask who holds the lock of the processes without taking it and let others run while it is busy, for games that spin at it") \
    X(SYSTEM, LATE_AWAY, SWITCH, "1", "Give the passers-by far outside the picture a new pose in every eighth frame only, with late_unseen") \
    X(SYSTEM, LATE_CLOTH, SWITCH, "1", "Move the cloth nobody sees in every fourth frame only") \
    X(SYSTEM, LATE_WRITE_BACK, SWITCH, "1", "Return old pictures to the game's memory over the next frames instead of stopping the GPU") \
    X(SYSTEM, ANSWER_PICTURES, SWITCH, "1", "Give the game what the GPU draws into a picture of one pixel, for games that read such a picture with the processor") \
    X(SYSTEM, KEEP_IMAGES, SWITCH, "1", "Remember the pictures and targets found until something at their address changes, instead of looking again") \
    X(SYSTEM, SKIP_EMPTY_EFFECTS, SWITCH, "1", "Copy the picture past an effect the game runs at zero strength") \
    X(SYSTEM, SKIP_UNREAD, SWITCH, "1", "Leave out pictures the game draws for effects that are not there") \
    X(SYSTEM, SKIP_ASIDE, SWITCH, "1", "Leave out of a shadow map of the sun what casts no shadow into the part of the picture the map is for") \
    X(SYSTEM, FAR_ROOFS, SWITCH, "1", "Let what is longer than 20 meters cast the shadow of the sun up to the distance of the PS4 when the rest ends near, off lets the sun shine through the roofs behind that end") \
    X(SYSTEM, RIMLESS_SHADOWS, SWITCH, "1", "Take the soft shadow under people and cars from inside its pixels and only from where the depth is the same, off leaves a light rim around wheels and boots") \
    X(SYSTEM, SKIP_MIRROR, SWITCH, "1", "Leave out a mirror that is outside the picture, for games that draw into it all the same") \
    X(SYSTEM, CONTROLLER_SPEAKER, SWITCH, "0", "Tell the game that the controller has a speaker, off brings the sounds meant for it to the main output") \
    X(SYSTEM, FAST_PITCH, SWITCH, "1", "Change the pitch of a sound with vector instructions and copy the sounds that keep their own, the samples are the same") \
    X(SYSTEM, CHANGED_VOICES, SWITCH, "1", "Look only at the voices something changed in, not at every voice the game may have") \
    X(SYSTEM, QUIET_EFFECTS, SWITCH, "1", "Let a sound effect rest while it hears silence and its own echo has faded") \
    X(SYSTEM, JOINED_FILTERS, SWITCH, "1", "Run the filters of a voice two at a time instead of one after another, for games that shape a sound with several") \
    X(SYSTEM, LONG_BLOCKS, SWITCH, "1", "Mix the sound 512 samples at a time instead of 256, half as many rounds with the same delay, for games that can change it; needs a restart") \
    X(SYSTEM, LAZY_PICTURES, SWITCH, "1", "Switch: leave the memory below a picture alone until the game or the GPU writes to it") \
    X(SYSTEM, READONLY_DEPTH, SWITCH, "1", "Switch: do not mark a read-only depth pass as a write hazard on pass_begin") \
    X(SYSTEM, SQUEEZE_TARGETS, SWITCH, "1", "Switch: let the GPU keep the colour pictures the game draws into compressed, turn it off if the picture has spots or squares") \
    X(SYSTEM, SKIP_LEVEL_FROM, NUMBER, "512", "Switch: compressed textures of this size and larger lose their top level, 0 keeps it") \
    X(DEBUG, RENDER, SWITCH, "1", "Draw the picture") \
    X(DEBUG, SHADOW_SIZE, NUMBER, "100", "Side of the shadow maps in percent of the size on the PS4, for games that can change it: 100, 75, 50") \
    X(DEBUG, SHADOW_DISTANCE, NUMBER, "100", "How far the sun and the moon cast shadows in percent of the distance on the PS4, for games that can change it: 100, 50, 25") \
    X(DEBUG, CORNER_SHADE, NUMBER, "3", "Size of the picture with the shade of corners, for games that can change it: 3 as on the PS4, 2 two thirds of its side, 1 half, 0 no shade") \
    X(DEBUG, ANISOTROPY, NUMBER, "8", "Most samples along a texture seen at an angle: 1, 2, 4, 8") \
    X(DEBUG, CLOTH, NUMBER, "3", "Physics of hair and cloth, for games that can change it: 3 as on the PS4, 2 with longer steps, 1 with the longest") \
    X(DEBUG, FOOT_RAYS, SWITCH, "1", "Fit the feet of people to the ground on the screen with rays as on the PS4, off is faster and takes the ground of the physics") \
    X(DEBUG, CROWD, NUMBER, "0", "Most passers-by at once, for games that can change it: 0 as many as the game wants, 45, 30") \
    X(DEBUG, FAR_DETAILS, NUMBER, "100", "How far small things are drawn in percent of the distance on the PS4, but nothing nearer than HIDE_BEYOND is hidden, for games that can change it: 100, 75, 50") \
    X(DEBUG, LATE_PEOPLE, SWITCH, "0", "Give passers-by further than 20 m a new pose in every second frame only, for games that can wait") \
    X(DEBUG, STOP_ON_INT, SWITCH, "1", "Stop after a failed check of the game") \
    X(DEBUG, HEARTBEAT_SECONDS, NUMBER, "5", "Seconds between reports on memory and threads") \
    X(DEBUG, PRINT_EVERY, NUMBER, "300", "Switch: frames between reports on the renderer") \
    X(DEBUG, NARROW_WAITS, NUMBER, "2", "Switch: what a wait that does not stop the whole GPU drops from its caches: 0 all of them, 1 all but the code of the shaders, 2 only what was written since the wait before") \
    X(DEBUG, GPU_WATCH, NUMBER, "240", "Switch: frames between timings of every shader, 0 never") \
    X(DEBUG, GPU_STEPS, SWITCH, "0", "Switch: every GPU call waits for the one before, so that the journal names the one that stops the GPU; turns itself on after a stop") \
    X(DEBUG, GPU_LISTS, SWITCH, "0", "Switch: copy every command sent to the GPU and compare the copy with the memory when the GPU is done or stops; turns itself on after a stop") \
    X(DEBUG, JOURNAL_DIRECT, SWITCH, "0", "Switch: write every line of the journal to the card before going on") \
    X(DEBUG, PROFILE_SECONDS, NUMBER, "0", "Switch: length of one part of the function profile, 0 is off") \
    X(DEBUG, MEASURE, TEXT, "", "Place where the port measures by itself what every setting of the picture costs, for games that have such places; the table is in the journal") \
    X(DEBUG, MEASURE_CODE, TEXT, "", "Switch to compare at the place of measure over four starts, off and on by turns, for those that work only from the start; the port sets it by itself") \
    X(DEBUG, MEASURE_SECONDS, NUMBER, "8", "Length of every step of measure, a shorter one only proves that measuring works") \
    X(DEBUG, MEASURE_ONLY, TEXT, "", "Names of groups or switches with commas between them: the places that measure by rounds give all their time to these") \
    X(DEBUG, EXTRA_WORK, NUMBER, "0", "Microseconds the thread of the GPU commands wastes in every frame, to see whether the measuring notices and whether this thread holds the frame") \
    X(DEBUG, INPUT, TEXT, "", "Script of buttons, see games/*/scenarios") \
    X(DEBUG, ARGUMENTS, TEXT, "", "Command line of the game, words with spaces between them") \
    X(DEBUG, TRACE_FILES, SWITCH, "0", "Print every file the game opens") \
    X(DEBUG, TRACE_MEMORY, SWITCH, "0", "Print every memory request of the game") \
    X(DEBUG, HIDE_BEYOND, NUMBER, "50", "Metres within which FAR_DETAILS hides nothing that the PS4 shows there") \
    X(MAC, SOUND_FILE, TEXT, "", "File for the sound of the main port") \
    X(MAC, SHOT_FOLDER, TEXT, "", "Folder for pictures, set by tools/mac/run_guard.py") \
    X(MAC, SHOT_EVERY, NUMBER, "0", "Save every so many frames as a picture") \
    X(MAC, WATCH_SECOND, NUMBER, "0", "Describe and save every pass of the frame at this second") \
    X(MAC, WATCH_SCENE, SWITCH, "0", "Do the same for the first frames of a scene") \
    X(MAC, EXPORT_SHADERS, SWITCH, "0", "Write every shader for tools/shaders/pack.cpp") \
    X(MAC, DUMP_SHADERS, SWITCH, "0", "Write the Metal text of every shader") \
    X(MAC, SKIP_SHADER, NUMBER, "0", "Hash of a shader to leave out") \
    X(MAC, CHECK_CHOICE, SWITCH, "0", "Compare the fast choice of a shader variant with the full search") \
    X(MAC, CHECK_READS, SWITCH, "0", "Compare every constant read beside unfinished GPU writes with the memory after a full wait") \
    X(MAC, LATE_NOISE, SWITCH, "0", "Fill the meshes late_skinning leaves with noise, so that a reader it misses shows") \
    X(MAC, ALWAYS_WAIT, SWITCH, "0", "Wait before every dispatch") \
    X(MAC, TRACE_IMAGES, SWITCH, "0", "Print every image the renderer makes") \
    X(MAC, TRACE_WRITE, NUMBER, "0", "Address whose writes by the GPU are printed") \
    X(MAC, TRACE_WRITE_SIZE, NUMBER, "0x1000000", "Size of the area trace_write looks at")

typedef enum {
#define X(section, name, kind, value, about) SET_##name,
    SETTINGS(X)
#undef X
    SETTING_COUNT
} Setting;

typedef struct {
    Setting setting;
    const char *value;
} GameSetting;

enum { SETTING_PARTS = 3, SETTING_STEPS = 3 };

typedef struct {
    Setting step;
    uint32_t count;
    Setting parts[SETTING_PARTS];
    struct {
        const char *step, *parts[SETTING_PARTS];
    } levels[SETTING_STEPS];
} SettingGroup;

extern const GameSetting game_settings[];
extern const uint32_t game_setting_count;
extern const SettingGroup setting_groups[];
extern const uint32_t setting_group_count;

void settings_start(void);
void setting_save(Setting setting, const char *value);
void setting_set(Setting setting, const char *value);
void setting_try(Setting setting, const char *value);
const char *setting_name(Setting setting);
bool setting_mixed(Setting step);
bool setting_of_picture(Setting setting);
uint64_t option(Setting setting);
const char *option_text(Setting setting);

#ifdef __cplusplus
}
#endif
