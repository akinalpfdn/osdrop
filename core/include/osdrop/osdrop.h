/*
 * Osdrop core — public C API.
 *
 * This is the only public header of the shared core library. It is consumed by C++ (Windows
 * engine), Swift (through the OsdropCore clang module) and C# (through P/Invoke), so it stays
 * plain C: opaque handles, POD structs and fixed-width integers only.
 */
#ifndef OSDROP_OSDROP_H
#define OSDROP_OSDROP_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Single source of truth for the core version; CMake parses these lines. */
#define OSDROP_CORE_VERSION_MAJOR 0
#define OSDROP_CORE_VERSION_MINOR 1
#define OSDROP_CORE_VERSION_PATCH 0

typedef struct osdrop_version {
    uint16_t major;
    uint16_t minor;
    uint16_t patch;
} osdrop_version;

/* Wire protocol constants (docs/PROTOCOL.md). */
#define OSDROP_PROTOCOL_VERSION 1
#define OSDROP_PROTOCOL_MINOR 2
#define OSDROP_MAX_CONTROL_MESSAGE_SIZE 65536
#define OSDROP_MAX_TRANSFER_MESSAGE_SIZE 65536
#define OSDROP_MAX_INPUT_PLAINTEXT_SIZE 1184
#define OSDROP_DEVICE_ID_SIZE 16
#define OSDROP_GROUP_ID_SIZE 16
#define OSDROP_KEY_SIZE 32

/* Capabilities feature bits (PROTOCOL.md "Capabilities"). */
#define OSDROP_FEATURE_TAKES_CONTROL 0x01u
#define OSDROP_FEATURE_DRAG_SOURCE 0x02u
#define OSDROP_FEATURE_DRAG_TARGET 0x04u
#define OSDROP_FEATURE_CLIPBOARD 0x08u
#define OSDROP_FEATURE_FILES 0x10u
#define OSDROP_FEATURE_WINDOWS 0x20u /* shows windows of the members; protocol minor 2 */

/*
 * Plain C enums: this header is consumed from C, Swift and C#. Each ends with a *_MAX_ENUM value
 * so the C++ side can receive any 32-bit value from a binding without undefined behaviour; it is
 * never a valid argument or result.
 */
/* NOLINTBEGIN(cppcoreguidelines-use-enum-class,performance-enum-size) */

/*
 * Result of every core call. Values are stable and documented in docs/PROTOCOL.md ("Error codes");
 * new codes are only ever appended. Platforms map them to localized messages; core never produces
 * user-facing text.
 */
typedef enum osdrop_result {
    OSDROP_OK = 0,
    OSDROP_ERROR_INVALID_ARGUMENT = 1,
    OSDROP_ERROR_BUFFER_TOO_SMALL = 2,
    OSDROP_ERROR_TRUNCATED = 3,
    OSDROP_ERROR_BAD_MAGIC = 4,
    OSDROP_ERROR_UNSUPPORTED_VERSION = 5,
    OSDROP_ERROR_UNKNOWN_TYPE = 6,
    OSDROP_ERROR_TRAILING_BYTES = 7,
    OSDROP_ERROR_VALUE_OUT_OF_RANGE = 8,
    OSDROP_ERROR_INVALID_STRING = 9,
    OSDROP_ERROR_TOO_LARGE = 10,
    OSDROP_ERROR_DECRYPTION_FAILED = 11,
    OSDROP_ERROR_HANDSHAKE_OUT_OF_ORDER = 12,
    OSDROP_ERROR_REPLAYED = 13,
    OSDROP_ERROR_NONCE_EXHAUSTED = 14,
    OSDROP_ERROR_INVALID_KEY = 15,
    OSDROP_ERROR_RANDOM_UNAVAILABLE = 16,
    OSDROP_ERROR_TIMED_OUT = 17,
    OSDROP_ERROR_CONNECTION_CLOSED = 18,
    OSDROP_ERROR_PEER_ERROR = 19,
    OSDROP_ERROR_UNEXPECTED_MESSAGE = 20,
    OSDROP_ERROR_NOT_TRUSTED = 21,
    OSDROP_ERROR_PAIRING_REJECTED = 22,
    OSDROP_ERROR_PEER_BUSY = 23,
    OSDROP_ERROR_INVALID_STATE = 24,
    OSDROP_ERROR_NETWORK = 25,
    OSDROP_ERROR_INTERNAL = 26,
    OSDROP_ERROR_PEER_SLEEPING = 27,
    OSDROP_ERROR_NOT_PERMITTED = 28,
    OSDROP_ERROR_GROUP_FULL = 29, /* the group already has the most computers allowed */
    OSDROP_ERROR_IN_ANOTHER_GROUP =
        30,                           /* the peer belongs to another group; one must leave first */
    OSDROP_ERROR_INVALID_LAYOUT = 31, /* monitors overlap, or a computer touches no other */
    OSDROP_ERROR_CANCELLED = 32,      /* a transfer was cancelled on either side */
    OSDROP_ERROR_IO = 33,             /* a file could not be read or written */
    OSDROP_ERROR_NO_SPACE = 34,       /* not enough free space for a transfer */
    OSDROP_ERROR_INTEGRITY_FAILED = 35, /* received content does not match the sender's digest */
    OSDROP_ERROR_NOT_FOUND = 36,        /* the offered item or file no longer exists */
    OSDROP_RESULT_MAX_ENUM = 0x7FFFFFFF
} osdrop_result;

typedef enum osdrop_wire_kind {
    OSDROP_WIRE_CONTROL_MESSAGE = 1,  /* one control message, without the TCP length prefix */
    OSDROP_WIRE_INPUT_DATAGRAM = 2,   /* one plaintext input datagram, without the AEAD tag */
    OSDROP_WIRE_TRANSFER_MESSAGE = 3, /* one transfer message, without the TCP length prefix */
    OSDROP_WIRE_VIDEO_DATAGRAM = 4,   /* one plaintext video datagram, without the AEAD tag */
    OSDROP_WIRE_KIND_MAX_ENUM = 0x7FFFFFFF
} osdrop_wire_kind;

typedef enum osdrop_platform {
    OSDROP_PLATFORM_MACOS = 1,
    OSDROP_PLATFORM_WINDOWS = 2,
    OSDROP_PLATFORM_ANDROID = 3,
    OSDROP_PLATFORM_IOS = 4,
    OSDROP_PLATFORM_MAX_ENUM = 0x7FFFFFFF
} osdrop_platform;

typedef enum osdrop_log_level {
    OSDROP_LOG_DEBUG = 1,
    OSDROP_LOG_INFO = 2,
    OSDROP_LOG_WARNING = 3,
    OSDROP_LOG_ERROR = 4,
    OSDROP_LOG_LEVEL_MAX_ENUM = 0x7FFFFFFF
} osdrop_log_level;

/* NOLINTEND(cppcoreguidelines-use-enum-class,performance-enum-size) */

/*
 * Cryptographically secure random bytes from the platform (SecRandomCopyBytes on macOS,
 * BCryptGenRandom on Windows, getrandom on Android). `fill` writes exactly `length` bytes and
 * returns OSDROP_OK, or returns any other code to report failure. It may be called from any thread.
 */
typedef struct osdrop_random_source {
    osdrop_result (*fill)(void* context, uint8_t* buffer, size_t length);
    void* context;
} osdrop_random_source;

/*
 * Version of the core library that is actually linked. Comparing it with the
 * OSDROP_CORE_VERSION_* macros seen at compile time detects header/library mismatches.
 * Thread-safe; may be called from any thread.
 */
osdrop_version osdrop_core_version(void);

/*
 * Protocol diagnostics. Both functions are pure and thread-safe; `data` may be NULL only when
 * `length` is 0.
 *
 * osdrop_protocol_validate decodes one message or datagram with every check the session applies
 * and writes its type (the PROTOCOL.md type value) to `out_type`.
 */
osdrop_result osdrop_protocol_validate(osdrop_wire_kind kind, const uint8_t* data, size_t length,
                                       uint8_t* out_type);

/*
 * Decodes and re-encodes. Encoding is canonical, so a valid input comes back byte for byte.
 * Writes the encoded size to `out_length`; fails with OSDROP_ERROR_BUFFER_TOO_SMALL if `capacity`
 * is not enough.
 */
osdrop_result osdrop_protocol_reencode(osdrop_wire_kind kind, const uint8_t* data, size_t length,
                                       uint8_t* out, size_t capacity, size_t* out_length);

/*
 * Device identity: a static X25519 key pair. Platforms store the 32-byte secret (Keychain, DPAPI);
 * core never persists it. All key buffers are OSDROP_KEY_SIZE bytes. Pure and thread-safe.
 *
 * osdrop_identity_generate creates a new key pair from `random`.
 */
osdrop_result osdrop_identity_generate(const osdrop_random_source* random, uint8_t* secret_key,
                                       uint8_t* public_key);

/* Imports a stored secret: rejects an all-zero one and derives its public key. */
osdrop_result osdrop_identity_public_key(const uint8_t* secret_key, uint8_t* public_key);

/* The device ID (OSDROP_DEVICE_ID_SIZE bytes, PROTOCOL.md "Conventions") of a public key. */
osdrop_result osdrop_identity_device_id(const uint8_t* public_key, uint8_t* device_id);

/*
 * Discovery (PROTOCOL.md "Discovery"): the Bonjour TXT record, so both platforms' DNS-SD code
 * shares one format and one set of checks. Pure and thread-safe.
 */
#define OSDROP_SERVICE_TYPE "_osdrop._tcp"
#define OSDROP_TXT_KEY_PROTOCOL_VERSION "pv"
#define OSDROP_TXT_KEY_PROTOCOL_MINOR "pm"
#define OSDROP_TXT_KEY_DEVICE_ID "id"
#define OSDROP_TXT_KEY_NAME "name"
#define OSDROP_TXT_KEY_OS "os"
#define OSDROP_TXT_KEY_GROUP_ID "grp"
#define OSDROP_TXT_VALUE_SIZE 65 /* the longest value (the 64-byte name) and its NUL */

typedef struct osdrop_advertisement {
    uint32_t protocol_version; /* OSDROP_PROTOCOL_VERSION when advertising */
    osdrop_platform platform;
    uint8_t protocol_minor; /* OSDROP_PROTOCOL_MINOR when advertising */
    uint8_t has_group;      /* 1 when group_id is set, 0 when the computer is in no group */
    uint8_t device_id[OSDROP_DEVICE_ID_SIZE];
    uint8_t group_id[OSDROP_GROUP_ID_SIZE]; /* never all zeros when has_group is 1 */
    char name[OSDROP_TXT_VALUE_SIZE];       /* NUL-terminated UTF-8, 1 to 64 bytes */
} osdrop_advertisement;

/* NUL-terminated TXT values; a key missing from a peer's record is an empty string. */
typedef struct osdrop_txt_record {
    char protocol_version[OSDROP_TXT_VALUE_SIZE];
    char protocol_minor[OSDROP_TXT_VALUE_SIZE];
    char device_id[OSDROP_TXT_VALUE_SIZE];
    char name[OSDROP_TXT_VALUE_SIZE];
    char os[OSDROP_TXT_VALUE_SIZE];
    char group_id[OSDROP_TXT_VALUE_SIZE];
} osdrop_txt_record;

osdrop_result osdrop_advertisement_to_txt(const osdrop_advertisement* advertisement,
                                          osdrop_txt_record* out_record);

/* A peer's record. A different protocol version is returned, not refused, so the UI can tell the
 * user to update the other computer. */
osdrop_result osdrop_advertisement_from_txt(const osdrop_txt_record* record,
                                            osdrop_advertisement* out_advertisement);

/*
 * The mesh and the group (PROTOCOL.md "Session flow" and "Group membership"): one encrypted
 * session with every member of this computer's group, on an I/O thread owned by core. Core decides
 * who is trusted from the group state the platform stores for it. Callbacks run on that thread;
 * they must return quickly and must not call osdrop_mesh_* functions themselves (post to another
 * queue instead). Every other function may be called from any thread.
 */
typedef struct osdrop_mesh osdrop_mesh;

/* A peer as its Hello and handshake describe it. */
typedef struct osdrop_peer {
    uint8_t device_id[OSDROP_DEVICE_ID_SIZE];
    uint8_t public_key[OSDROP_KEY_SIZE];
    osdrop_platform platform;
    uint8_t protocol_minor;
    uint8_t has_group;
    uint8_t group_id[OSDROP_GROUP_ID_SIZE];
    char name[OSDROP_TXT_VALUE_SIZE]; /* NUL-terminated UTF-8 */
} osdrop_peer;

/* What this computer accepts from one member; each field is 0 or 1. New members get all three. */
/* NOLINTBEGIN(cppcoreguidelines-use-enum-class,performance-enum-size) */
/* Why the computer a shared window belongs to ended it (PROTOCOL.md "WindowClose"). */
typedef enum osdrop_window_close_reason {
    OSDROP_WINDOW_BROUGHT_BACK = 1,
    OSDROP_WINDOW_APP_CLOSED = 2,
    OSDROP_WINDOW_CLOSE_FAILED = 3, /* its picture could not be captured or encoded */
    OSDROP_WINDOW_CLOSE_REASON_MAX_ENUM = 0x7FFFFFFF
} osdrop_window_close_reason;

/* Why the computer that shows a shared window gave it back (PROTOCOL.md "WindowReturn"). */
typedef enum osdrop_window_return_reason {
    OSDROP_WINDOW_CLOSED_BY_USER = 1,
    OSDROP_WINDOW_NOT_PERMITTED = 2,
    OSDROP_WINDOW_RETURN_FAILED = 3, /* it cannot show the picture */
    OSDROP_WINDOW_BUSY = 4,          /* it shows as many windows as it can */
    OSDROP_WINDOW_DRAGGED = 5,       /* its user dragged it back */
    OSDROP_WINDOW_RETURN_REASON_MAX_ENUM = 0x7FFFFFFF
} osdrop_window_return_reason;

/* The cursor an app shows over a shared window; each computer draws its own (PROTOCOL.md
 * "WindowCursor"). */
typedef enum osdrop_cursor_kind {
    OSDROP_CURSOR_HIDDEN = 0,
    OSDROP_CURSOR_ARROW = 1,
    OSDROP_CURSOR_TEXT = 2,
    OSDROP_CURSOR_LINK = 3,
    OSDROP_CURSOR_CROSSHAIR = 4,
    OSDROP_CURSOR_NOT_ALLOWED = 5,
    OSDROP_CURSOR_RESIZE_HORIZONTAL = 6,
    OSDROP_CURSOR_RESIZE_VERTICAL = 7,
    OSDROP_CURSOR_RESIZE_DIAGONAL_DOWN = 8, /* between top left and bottom right */
    OSDROP_CURSOR_RESIZE_DIAGONAL_UP = 9,   /* between bottom left and top right */
    OSDROP_CURSOR_MOVE = 10,
    OSDROP_CURSOR_GRAB = 11,
    OSDROP_CURSOR_GRABBING = 12,
    OSDROP_CURSOR_WAIT = 13,
    OSDROP_CURSOR_KIND_MAX_ENUM = 0x7FFFFFFF
} osdrop_cursor_kind;
/* NOLINTEND(cppcoreguidelines-use-enum-class,performance-enum-size) */

typedef struct osdrop_window_look {
    uint16_t pixel_width; /* the encoded picture: even, 2 to 8192 */
    uint16_t pixel_height;
    uint16_t scale_percent; /* pixels per point, times 100: 100 to 500 */
    const char* title;      /* NUL-terminated UTF-8, 0 to 255 bytes */
} osdrop_window_look;

/* What a shown window has of this computer's input. */
typedef struct osdrop_window_presence {
    uint8_t hovered; /* 1 while the cursor is over the picture, or a button pressed there is held */
    uint8_t keyboard;  /* 1 while the window has the keyboard */
    uint8_t modifiers; /* held as it got the keyboard: bits 0 to 7 for HID usages 0xE0 to 0xE7 */
    uint8_t caps_lock;
} osdrop_window_presence;

/* One encoded frame: an H.264 access unit in Annex B form. */
typedef struct osdrop_video_frame {
    const uint8_t* data;
    size_t size;
    uint64_t capture_time_us; /* the owner's monotonic clock */
    uint8_t keyframe;         /* 1 for a frame that decodes on its own */
    uint8_t codec_config;     /* 1 when it carries SPS and PPS; only with keyframe */
} osdrop_video_frame;

typedef struct osdrop_permissions {
    uint8_t control;   /* may control this computer */
    uint8_t files;     /* may send files to it */
    uint8_t clipboard; /* may share clipboards with it, both ways */
} osdrop_permissions;

typedef struct osdrop_member {
    uint8_t device_id[OSDROP_DEVICE_ID_SIZE];
    uint8_t public_key[OSDROP_KEY_SIZE];
    osdrop_platform platform;
    char name[OSDROP_TXT_VALUE_SIZE]; /* NUL-terminated UTF-8, as it was when it joined */
    osdrop_permissions permissions;
    uint8_t self;      /* 1 for this computer */
    uint8_t connected; /* 1 while a session with it is established */
} osdrop_member;

/* A device blocked from the group: every member refuses it before any pairing code. */
typedef struct osdrop_blocked_device {
    uint8_t device_id[OSDROP_DEVICE_ID_SIZE];
    osdrop_platform platform;
    char name[OSDROP_TXT_VALUE_SIZE]; /* NUL-terminated UTF-8, as it was when it was blocked */
} osdrop_blocked_device;

typedef struct osdrop_session_stats {
    uint32_t rtt_us;
    int64_t clock_offset_us; /* the peer's clock minus this computer's */
    uint64_t datagrams_rejected;
    uint64_t stale_motion_dropped;
} osdrop_session_stats;

/* NOLINTBEGIN(cppcoreguidelines-use-enum-class,performance-enum-size) */
typedef enum osdrop_object_kind {
    OSDROP_OBJECT_DRAG = 1,      /* object_id: the drag ID; item_index: the item in the DragOffer */
    OSDROP_OBJECT_CLIPBOARD = 2, /* object_id: the clip ID; item_index: the format code */
    OSDROP_OBJECT_SENT = 3,      /* object_id: the send ID; item_index: the item in the send */
    OSDROP_OBJECT_KIND_MAX_ENUM = 0x7FFFFFFF
} osdrop_object_kind;
/* NOLINTEND(cppcoreguidelines-use-enum-class,performance-enum-size) */

/* One item a transfer moves (PROTOCOL.md "Transfer streams"). */
typedef struct osdrop_object_ref {
    osdrop_object_kind kind;
    uint64_t object_id; /* not 0 */
    uint32_t item_index;
} osdrop_object_ref;

/* NOLINTBEGIN(cppcoreguidelines-use-enum-class,performance-enum-size) */
typedef enum osdrop_clipboard_format {
    OSDROP_CLIPBOARD_TEXT = 1,  /* plain text, UTF-8 */
    OSDROP_CLIPBOARD_RTF = 2,   /* rich text */
    OSDROP_CLIPBOARD_HTML = 3,  /* HTML, UTF-8 */
    OSDROP_CLIPBOARD_IMAGE = 4, /* PNG */
    OSDROP_CLIPBOARD_FILES = 5, /* files and folders, fetched with osdrop_mesh_receive */
    OSDROP_CLIPBOARD_FORMAT_MAX_ENUM = 0x7FFFFFFF
} osdrop_clipboard_format;
/* NOLINTEND(cppcoreguidelines-use-enum-class,performance-enum-size) */

/* One format of a copy on this computer, with its bytes. */
typedef struct osdrop_clipboard_content {
    osdrop_clipboard_format format; /* TEXT, RTF, HTML or IMAGE */
    const uint8_t* data;
    size_t size;
} osdrop_clipboard_content;

/* One format of a copy on another member, as announced. */
typedef struct osdrop_announced_format {
    osdrop_clipboard_format format;
    uint64_t byte_count; /* for FILES, the total of the files */
} osdrop_announced_format;

/* NOLINTBEGIN(cppcoreguidelines-use-enum-class,performance-enum-size) */
typedef enum osdrop_input_kind {
    OSDROP_INPUT_POINTER = 1, /* physical: x, y where this computer's cursor is, dx, dy the
                                 movement; to inject: move the cursor to x, y */
    OSDROP_INPUT_KEY = 2,
    OSDROP_INPUT_BUTTON = 3,
    OSDROP_INPUT_SCROLL = 4,
    OSDROP_INPUT_CAPS_LOCK = 5, /* to inject only: `action` 1 turns Caps Lock on, 2 off */
    OSDROP_INPUT_KIND_MAX_ENUM = 0x7FFFFFFF
} osdrop_input_kind;
/* NOLINTEND(cppcoreguidelines-use-enum-class,performance-enum-size) */

/*
 * One input event: physical input this computer captured, or input another computer sends to be
 * injected here. Positions are native, in 1/16 point (docs/PROTOCOL.md, "Conventions"); buttons
 * and scrolls to inject carry the position they happen at.
 */
typedef struct osdrop_input {
    osdrop_input_kind kind;
    int32_t x;
    int32_t y;
    int32_t dx; /* pointer: 1/16 point; scroll: 1/256 of a unit, positive moves content
                   right and down */
    int32_t dy;
    uint16_t page;        /* key: 7 keyboard, 12 consumer */
    uint16_t usage;       /* key: the HID usage */
    uint8_t action;       /* key: 1 down, 2 up, 3 repeat; button: 1 down, 2 up */
    uint8_t button;       /* 0 left, 1 right, 2 middle, 3-31 others */
    uint8_t click_count;  /* button: 1 or more, from this computer's double-click settings */
    uint8_t scroll_unit;  /* 1 lines (wheels), 2 points (trackpads, continuous wheels) */
    uint8_t scroll_phase; /* 0 none, 1 may begin, 2 began, 3 changed, 4 ended, 5 cancelled */
    uint8_t momentum;     /* 0 none, 1 began, 2 changed, 3 ended */
} osdrop_input;

/* NOLINTBEGIN(cppcoreguidelines-use-enum-class,performance-enum-size) */
typedef enum osdrop_drag_outcome {
    OSDROP_DRAG_DROPPED = 1,   /* the drop took the items */
    OSDROP_DRAG_CANCELLED = 2, /* nothing took them: Escape, or a place that takes nothing */
    OSDROP_DRAG_FAILED = 3,    /* the drag could not start */
    OSDROP_DRAG_OUTCOME_MAX_ENUM = 0x7FFFFFFF
} osdrop_drag_outcome;

/* How files sent to one member ended (PROTOCOL.md "Sending files"). */
typedef enum osdrop_send_outcome {
    OSDROP_SEND_RECEIVED = 1, /* every item arrived */
    OSDROP_SEND_DECLINED = 2, /* the member did not take them, or may not send this one files */
    OSDROP_SEND_FAILED = 3,   /* an item could not travel, or the session ended first */
    OSDROP_SEND_OUTCOME_MAX_ENUM = 0x7FFFFFFF
} osdrop_send_outcome;
/* NOLINTEND(cppcoreguidelines-use-enum-class,performance-enum-size) */

/* A file or folder of a drag that arrives here (docs/PROTOCOL.md, "0x31 DragOffer"). */
typedef struct osdrop_drag_item {
    uint8_t is_folder;        /* 0 or 1 */
    uint64_t byte_count;      /* the file's size, or the total of the files in the folder */
    const char* content_type; /* NUL-terminated Uniform Type Identifier */
    const char* name;         /* NUL-terminated UTF-8, NFC */
} osdrop_drag_item;

/* A file or folder of a drag on this computer. */
typedef struct osdrop_dragged_item {
    const char* path;         /* NUL-terminated, absolute */
    const char* content_type; /* NUL-terminated Uniform Type Identifier; replaced when invalid */
} osdrop_dragged_item;

/* An entry of an item this computer receives, as it will be created here. */
typedef struct osdrop_received_entry {
    const char* path;    /* NUL-terminated UTF-8, '/' between names, relative to the destination,
                            with names mapped for this computer; a top-level name taken in the
                            destination is numbered when the entry is placed */
    uint8_t kind;        /* 1 file, 2 folder, 3 link */
    uint64_t byte_count; /* a file's size */
    int64_t modified_us; /* microseconds since 1970-01-01 UTC */
} osdrop_received_entry;

typedef struct osdrop_transfer_progress {
    uint64_t transfer_id;
    uint64_t bytes_done;
    uint64_t bytes_total;
    uint64_t files_done;
    uint64_t files_total;
} osdrop_transfer_progress;

/* Every callback may be NULL; `context` is passed back unchanged. */
typedef struct osdrop_mesh_callbacks {
    void* context;
    /*
     * The group state changed: store the `size` bytes at `state` in the secure store (Keychain,
     * DPAPI) and pass them to osdrop_mesh_create next time. `group_id` is the group to advertise
     * in the TXT record, NULL when in no group. Both pointers are valid during the call only.
     */
    void (*group_changed)(void* context, const uint8_t* state, size_t size,
                          const uint8_t* group_id);
    /* No longer in the group: OSDROP_OK when this computer left, NOT_TRUSTED when a member removed
     * it. */
    void (*left_group)(void* context, osdrop_result reason);
    /*
     * The arrangement or a member's screens changed: store the `size` bytes at `state` with the
     * settings (UserDefaults, JSON) and pass them to osdrop_mesh_create next time; read the new
     * arrangement with osdrop_mesh_layout. Valid during the call only.
     */
    void (*layout_changed)(void* context, const uint8_t* state, size_t size);
    /* A first pairing: show `code` (000000-999999); answer with osdrop_mesh_confirm_pairing. */
    void (*pairing_code)(void* context, uint64_t connection, uint32_t code,
                         const osdrop_peer* peer);
    void (*pairing_failed)(void* context, uint64_t connection, osdrop_result reason);
    /* A member's session is established; `features` is what it offers this computer. */
    void (*peer_connected)(void* context, const osdrop_peer* peer, uint32_t features);
    /* `reason` is OSDROP_OK for an orderly end. */
    void (*peer_disconnected)(void* context, const uint8_t* device_id, osdrop_result reason);
    /* 0: silent for 750 ms, input to and from it stops; 1: heard from again. */
    void (*peer_responsive)(void* context, const uint8_t* device_id, uint8_t responsive);
    void (*stats)(void* context, const uint8_t* device_id, const osdrop_session_stats* stats);
    /* One line, NUL-terminated; never contains keys, keystrokes or file contents. */
    void (*log)(void* context, osdrop_log_level level, const char* message);
    /*
     * An offered item was scanned: OSDROP_OK with the bytes of its files, its entries and the
     * entries that cannot travel (left out), or why it cannot be sent.
     */
    void (*offer_ready)(void* context, const osdrop_object_ref* item, osdrop_result result,
                        uint64_t total_bytes, uint64_t entry_count, uint64_t skipped);
    /* At most every 100 ms while a transfer this computer receives makes progress. */
    void (*transfer_progress)(void* context, const osdrop_transfer_progress* progress);
    /*
     * The end of a transfer this computer receives. OSDROP_OK: `items` are the item's top-level
     * files and folders as created (absolute UTF-8 paths, NUL-terminated, valid during the call),
     * `skipped_links` the links not recreated. Otherwise the reason, after everything the
     * transfer created was removed.
     */
    void (*transfer_finished)(void* context, uint64_t transfer_id, osdrop_result result,
                              const char* const* items, size_t item_count, uint64_t skipped_links);
    /*
     * Another member's copy is now the newest (the latest copy wins): `formats` (valid during
     * the call) are what can be fetched with item {OSDROP_OBJECT_CLIPBOARD, clip_id, format}.
     */
    void (*clipboard_changed)(void* context, const uint8_t* device_id, uint64_t clip_id,
                              const osdrop_announced_format* formats, size_t count);
    /* The end of osdrop_mesh_fetch_content: OSDROP_OK with the content (valid during the call),
     * or the reason. */
    void (*content_received)(void* context, uint64_t transfer_id, osdrop_result result,
                             const uint8_t* data, size_t size);
    /*
     * The cursor went to the member `device_id`: capture this computer's input and hide its
     * cursor. The keys in `release_here` (KEY events with action 2) went down on this computer;
     * release them here, since their release now goes to the other computer.
     */
    void (*capture_began)(void* context, const uint8_t* device_id, const osdrop_input* release_here,
                          size_t count);
    /*
     * The cursor came back from `device_id`: give the input back and show the cursor at `x`, `y`.
     * `reason`: 1 pushed back, 2 hotkey, 3 capture lost, 4 refused (`refused`: 1 locked,
     * 2 asleep, 3 not permitted, 4 busy; otherwise 0), 5 someone used the other computer, 6 the
     * other computer stopped answering, left or stopped accepting control. `caps_lock` (0 or 1)
     * is Caps Lock as the user left it on the other computers: set it here.
     */
    void (*capture_ended)(void* context, const uint8_t* device_id, int32_t x, int32_t y,
                          uint8_t reason, uint8_t refused, uint8_t caps_lock);
    /* The member `controller_id` controls this computer now; NULL when the control ended. */
    void (*controlled)(void* context, const uint8_t* controller_id);
    /* Input from the controller to apply here as if this computer's own devices produced it. */
    void (*inject)(void* context, const osdrop_input* input);
    /* While this computer is controlled: motion latency from the controller's capture to here. */
    void (*input_latency)(void* context, const uint8_t* controller_id, uint32_t samples,
                          uint32_t median_us, uint32_t p99_us);
    /*
     * A drag came here with the cursor: start a drag of `items` at `x`, `y`, pressing the left
     * button there. Fetch each item from `source_id` with osdrop_mesh_receive (OBJECT_DRAG,
     * object_id `drag_id`, item_index its place in `items`) when the drop asks for it, and report
     * how the drag ended with osdrop_mesh_drop_finished.
     */
    void (*drag_arrived)(void* context, const uint8_t* source_id, uint32_t drag_id, int32_t x,
                         int32_t y, const osdrop_drag_item* items, size_t count);
    /* The drag `drag_id` left this computer, or cannot go on: end it without a drop. A held left
     * button is released afterwards. */
    void (*drag_withdrawn)(void* context, uint32_t drag_id);
    /* This computer's drag `drag_id` waits at the edge where it left: end it by releasing the left
     * button there, as a copy for DROPPED, sliding back otherwise. */
    void (*drag_ended)(void* context, uint32_t drag_id, osdrop_drag_outcome outcome);
    /* This computer's drag of promised files is wanted on another computer: take its files at
     * the edge (the drag ends there) and report them with osdrop_mesh_drag_started, or no items
     * when they do not come. */
    void (*drag_wanted)(void* context);
    /*
     * The member `device_id` fetches `item`, which this computer offered: about every 100 ms
     * while its files' content goes out, and once at the end. `state`: 1 sending, 2 done (every
     * byte went out), 3 stopped (the member stopped asking, or the item was withdrawn).
     */
    void (*send_progress)(void* context, const uint8_t* device_id, const osdrop_object_ref* item,
                          uint64_t bytes_sent, uint64_t bytes_total, uint8_t state);
    /*
     * A transfer this computer receives knows its entries (valid during the call), before any of
     * their content: `entries[i]` is the entry that entry_written calls `i`.
     */
    void (*transfer_planned)(void* context, uint64_t transfer_id,
                             const osdrop_received_entry* entries, size_t count);
    /*
     * A file of a transfer this computer receives, written front to back: its first `bytes` bytes
     * are on disk at `path` (absolute UTF-8, NUL-terminated, valid during the call), a temporary
     * file while `complete` is 0, then the file in its place, verified (1). Open the temporary
     * with sharing that lets it be written, renamed and deleted: it moves when it completes and
     * goes away when the transfer fails. Every chunk is reported.
     */
    void (*entry_written)(void* context, uint64_t transfer_id, uint32_t entry, const char* path,
                          uint64_t bytes, uint8_t complete);
    /*
     * The member `device_id` sent this computer files (protocol minor 1). Fetch each with
     * osdrop_mesh_receive (OBJECT_SENT, object_id `send_id`, item_index its place in `items`),
     * then answer with osdrop_mesh_answer_send; answer DECLINED to take none. Valid during the
     * call only.
     */
    void (*send_arrived)(void* context, const uint8_t* device_id, uint64_t send_id,
                         const osdrop_drag_item* items, size_t count);
    /* A send from this computer ended: the member's answer, or FAILED. */
    void (*send_finished)(void* context, const uint8_t* device_id, uint64_t send_id,
                          osdrop_send_outcome outcome);
    /*
     * Shared windows (PROTOCOL.md "Shared windows"), protocol minor 2. A computer that announces
     * OSDROP_FEATURE_WINDOWS sets the window_opened, window_updated, window_closed and
     * window_frame callbacks; one that shares windows sets the first two.
     *
     * A window this computer shares came back: bring it to this computer's own screen. `reason`
     * is an osdrop_window_return_reason, or 0 when the other computer went away. `grab` is where
     * the user holds a DRAGGED window, in thousandths of its width from the left, otherwise 0.
     */
    void (*window_returned)(void* context, uint32_t window_id, uint8_t reason, uint16_t grab);
    /* Encode the shared window's current picture as a keyframe, also when it did not change. */
    void (*window_keyframe_needed)(void* context, uint32_t window_id);
    /*
     * Input for the shared window, from the computer that shows it: positions are in 1/16 pixel of
     * its picture, and otherwise as for `inject`. Every key and button that goes down comes up
     * again, however the window ends. window_presence says whether the other computer's cursor is
     * over the picture, and whether the window has its keyboard.
     */
    void (*window_presence)(void* context, uint32_t window_id, uint8_t hovered, uint8_t keyboard);
    void (*window_input)(void* context, uint32_t window_id, const osdrop_input* input);
    /*
     * The other computer's user gave the shared window another size: `width` and `height` of its
     * whole picture, in points. Resize it as far as its app allows, and report the size it got with
     * osdrop_mesh_update_window, also when that is the one it had.
     */
    void (*window_resize)(void* context, uint32_t window_id, uint16_t width, uint16_t height);
    /* The member `device_id` shows a window on this computer. `look` and `app_name` (UTF-8) are
     * valid during the call only. IDs are the member's own: two members may use the same one.
     * `dragged` (0 or 1): it was dragged here and goes under the cursor, held at `grab` thousandths
     * of its width from the left; call osdrop_mesh_window_placed once it is there. */
    void (*window_opened)(void* context, const uint8_t* device_id, uint32_t window_id,
                          const osdrop_window_look* look, const char* app_name, uint8_t dragged,
                          uint16_t grab);
    void (*window_updated)(void* context, const uint8_t* device_id, uint32_t window_id,
                           const osdrop_window_look* look);
    /* `reason` is an osdrop_window_close_reason, or 0 when the member went away or its permission
     * to show windows was turned off. */
    void (*window_closed)(void* context, const uint8_t* device_id, uint32_t window_id,
                          uint8_t reason);
    /* The cursor to show over the window: an osdrop_cursor_kind. */
    void (*window_cursor)(void* context, const uint8_t* device_id, uint32_t window_id,
                          uint8_t kind);
    /* The icon of the window's app: a PNG image of at most 256 pixels a side, unchecked beyond its
     * size; valid during the call. It comes after window_opened, or never. */
    void (*window_icon)(void* context, const uint8_t* device_id, uint32_t window_id,
                        const uint8_t* png, size_t size);
    /* The window's next frame, in order; its data is valid during the call only. */
    void (*window_frame)(void* context, const uint8_t* device_id, uint32_t window_id,
                         const osdrop_video_frame* frame);
    /*
     * The cursor carried the window that osdrop_mesh_window_drag_started reported to the member
     * `target_id`. End its move here, which includes releasing the left button, and send it there:
     * share it when it is this computer's own (`owner_id` this computer, `window_id` 0), otherwise
     * return it with OSDROP_WINDOW_DRAGGED.
     */
    void (*window_taken)(void* context, const uint8_t* owner_id, uint32_t window_id,
                         const uint8_t* target_id);
    /* 1: the cursor came here with a window that is on its way, its left button still down. 0: the
     * button went up or the cursor left; the window may come only after that. */
    void (*window_held)(void* context, uint8_t held);
} osdrop_mesh_callbacks;

typedef struct osdrop_mesh_config {
    const uint8_t* secret_key; /* OSDROP_KEY_SIZE bytes, from osdrop_identity_generate */
    const char* device_name;   /* NUL-terminated UTF-8, 1 to 64 bytes */
    osdrop_platform platform;
    const uint8_t* group_state; /* the bytes last given to group_changed; NULL the first time */
    size_t group_state_size;
    const uint8_t* layout_state; /* the bytes last given to layout_changed; NULL the first time */
    size_t layout_state_size;
    uint32_t features;            /* Capabilities bits (PROTOCOL.md) */
    uint8_t max_transfer_streams; /* 1 to 8 */
    uint16_t listen_port;         /* 0: any; a taken port falls back to any */
} osdrop_mesh_config;

/*
 * Starts listening and the I/O thread. `random` and `callbacks` are copied; their contexts must
 * stay valid until osdrop_mesh_destroy returns. Fails with UNSUPPORTED_VERSION for a group state
 * written by a newer Osdrop (keep it; do not overwrite it) and with another decoding error for a
 * damaged one.
 */
osdrop_result osdrop_mesh_create(const osdrop_mesh_config* config,
                                 const osdrop_random_source* random,
                                 const osdrop_mesh_callbacks* callbacks, osdrop_mesh** out_mesh);

/* Ends every session (Bye: application quit) and joins the I/O thread; NULL is ignored. */
void osdrop_mesh_destroy(osdrop_mesh* mesh);

osdrop_result osdrop_mesh_listen_port(const osdrop_mesh* mesh, uint16_t* out_port);
osdrop_result osdrop_mesh_device_id(const osdrop_mesh* mesh, uint8_t* out_device_id);
/* The group to advertise; `*out_has_group` is 0 when in no group. */
osdrop_result osdrop_mesh_group_id(osdrop_mesh* mesh, uint8_t* out_group_id,
                                   uint8_t* out_has_group);

/* From discovery: a computer advertising `group_id` (NULL: none) at `host`:`port`. */
osdrop_result osdrop_mesh_peer_discovered(osdrop_mesh* mesh, const uint8_t* device_id,
                                          const uint8_t* group_id, const char* host, uint16_t port);
osdrop_result osdrop_mesh_peer_lost(osdrop_mesh* mesh, const uint8_t* device_id);

/*
 * Dials `host`:`port` to pair; the connection identifies later callbacks. The computer in a group
 * adds the other to it; when neither is in one, they create one. Computers in different groups
 * are refused (IN_ANOTHER_GROUP), as is a full group (GROUP_FULL).
 */
osdrop_result osdrop_mesh_pair(osdrop_mesh* mesh, const char* host, uint16_t port,
                               uint64_t* out_connection);
osdrop_result osdrop_mesh_confirm_pairing(osdrop_mesh* mesh, uint64_t connection, uint8_t accepted);

/*
 * The group's members, this computer included, into `out` (room for `capacity`). `*out_count` is
 * the number of members; BUFFER_TOO_SMALL when it exceeds `capacity`.
 */
osdrop_result osdrop_mesh_members(osdrop_mesh* mesh, osdrop_member* out, size_t capacity,
                                  size_t* out_count);
/*
 * Group commands. They fail with INVALID_STATE when this computer is in no group and with
 * INVALID_ARGUMENT for this computer itself or a device that is not a member.
 *
 * osdrop_mesh_revoke removes a member from the group everywhere; it is told it was removed.
 */
osdrop_result osdrop_mesh_revoke(osdrop_mesh* mesh, const uint8_t* device_id);
/* Leaves the group: members learn it, sessions end, then group_changed and left_group. */
osdrop_result osdrop_mesh_leave_group(osdrop_mesh* mesh);
/*
 * Blocks: osdrop_mesh_block blocks a device everywhere in the group, so every member refuses it
 * before any pairing code. A member is removed as by osdrop_mesh_revoke; a computer whose pairing
 * code is shown here is refused. They also work in no group, and blocks outlive leaving a group.
 * INVALID_ARGUMENT for this computer itself, for a device nothing here names (not a member, not
 * blocked before, no code shown), and for unblocking a device that is not blocked. group_changed
 * follows; osdrop_mesh_blocked lists the blocked devices like osdrop_mesh_members.
 */
osdrop_result osdrop_mesh_block(osdrop_mesh* mesh, const uint8_t* device_id);
osdrop_result osdrop_mesh_unblock(osdrop_mesh* mesh, const uint8_t* device_id);
osdrop_result osdrop_mesh_blocked(osdrop_mesh* mesh, osdrop_blocked_device* out, size_t capacity,
                                  size_t* out_count);
/* What this computer accepts from one member; the member is told at once. */
osdrop_result osdrop_mesh_set_permissions(osdrop_mesh* mesh, const uint8_t* device_id,
                                          const osdrop_permissions* permissions);
/*
 * Ends every session before sleep (peers see PEER_SLEEPING) or quitting. After sleeping == 1
 * nothing is dialled, and a peer that connects is told this computer sleeps, until
 * osdrop_mesh_resume: the computer also wakes in the dark, without its user.
 */
osdrop_result osdrop_mesh_close_all(osdrop_mesh* mesh, uint8_t sleeping);
/* The computer woke and its user is back: the group's members are dialled again. */
osdrop_result osdrop_mesh_resume(osdrop_mesh* mesh);

/*
 * The shared arrangement (PROTOCOL.md "Arrangement"). Coordinates are int32 in 1/16 of a unit:
 * logical (macOS points, Windows device-independent pixels) or native, the units the computer's
 * own cursor moves in (macOS points, Windows physical pixels).
 */
#define OSDROP_MONITOR_KEY_SIZE 16
#define OSDROP_MAX_MONITORS 16

typedef struct osdrop_rect {
    int32_t x;
    int32_t y;
    int32_t width;
    int32_t height;
} osdrop_rect;

typedef struct osdrop_monitor {
    uint8_t key[OSDROP_MONITOR_KEY_SIZE]; /* stable identity of the monitor on its computer */
    osdrop_rect frame;                    /* logical, in the computer's own desktop */
    osdrop_rect native;                   /* native; on macOS the same as `frame` */
    uint16_t pixel_width;
    uint16_t pixel_height;
    uint8_t primary; /* exactly one monitor of a computer is primary */
} osdrop_monitor;

/* Where a computer's logical origin sits in the arrangement. */
typedef struct osdrop_placement {
    uint8_t device_id[OSDROP_DEVICE_ID_SIZE];
    int32_t x;
    int32_t y;
    uint8_t detached; /* 1: kept out of crossings */
} osdrop_placement;

/* A computer of the arrangement with its monitors. */
typedef struct osdrop_layout_computer {
    uint8_t placed; /* 0: not in the arrangement yet; `placement` then holds only the device ID */
    osdrop_placement placement;
    uint8_t monitor_count; /* 1 to OSDROP_MAX_MONITORS */
    osdrop_monitor monitors[OSDROP_MAX_MONITORS];
} osdrop_layout_computer;

/* NOLINTBEGIN(cppcoreguidelines-use-enum-class,performance-enum-size) */
typedef enum osdrop_layout_problem_kind {
    OSDROP_LAYOUT_OVERLAP = 1,     /* the monitors of two computers overlap */
    OSDROP_LAYOUT_UNREACHABLE = 2, /* a computer touches no other and is not detached */
    OSDROP_LAYOUT_PROBLEM_MAX_ENUM = 0x7FFFFFFF
} osdrop_layout_problem_kind;
/* NOLINTEND(cppcoreguidelines-use-enum-class,performance-enum-size) */

typedef struct osdrop_layout_problem {
    osdrop_layout_problem_kind kind;
    uint8_t device_id[OSDROP_DEVICE_ID_SIZE];
    uint8_t other_device_id[OSDROP_DEVICE_ID_SIZE]; /* zeros for UNREACHABLE */
} osdrop_layout_problem;

/*
 * This computer's monitors, at start and after every display change. VALUE_OUT_OF_RANGE for
 * monitors a ScreenReport cannot carry (sizes, coordinates, not exactly one primary).
 */
osdrop_result osdrop_mesh_set_screens(osdrop_mesh* mesh, const osdrop_monitor* monitors,
                                      size_t count);
/*
 * The members whose screens are known, this computer included, into `out` (room for
 * `capacity`). `*out_count` is their number; BUFFER_TOO_SMALL when it exceeds `capacity`.
 */
osdrop_result osdrop_mesh_layout(osdrop_mesh* mesh, osdrop_layout_computer* out, size_t capacity,
                                 size_t* out_count);
/*
 * A new arrangement from the editor, shared with every member. INVALID_LAYOUT when
 * osdrop_layout_check finds problems with the members' screens; INVALID_ARGUMENT for a computer
 * that is not a member or appears twice.
 */
osdrop_result osdrop_mesh_set_layout(osdrop_mesh* mesh, const osdrop_placement* placements,
                                     size_t count);

/*
 * Transfers (DEVPLAN, Phase 13). File work runs on a thread of its own; results arrive through the
 * offer_ready, transfer_progress and transfer_finished callbacks.
 *
 * osdrop_mesh_offer offers local files and folders (`path_count` absolute UTF-8 paths) as one
 * item to the members in `audience` (`audience_count` device IDs of OSDROP_DEVICE_ID_SIZE bytes,
 * one after another). Links inside folders travel as links; a path that is itself a link is
 * followed. It replaces an earlier offer of the same item, and scanning starts at once.
 */
osdrop_result osdrop_mesh_offer(osdrop_mesh* mesh, const osdrop_object_ref* item,
                                const char* const* paths, size_t path_count,
                                const uint8_t* audience, size_t audience_count);
/* Withdraws every item of an object; members fetching them get CANCELLED. */
osdrop_result osdrop_mesh_withdraw(osdrop_mesh* mesh, osdrop_object_kind kind, uint64_t object_id);
/*
 * Fetches an item a member offered into the folder `destination` (absolute UTF-8). Names the
 * folder already holds are numbered ("name (2)"). The transfer ends with TOO_LARGE when its files
 * add up to more than `max_bytes` (UINT64_MAX: no limit). NOT_PERMITTED when the member may not
 * send this computer files, INVALID_STATE when it is not connected.
 */
osdrop_result osdrop_mesh_receive(osdrop_mesh* mesh, const uint8_t* device_id,
                                  const osdrop_object_ref* item, const char* destination,
                                  uint64_t max_bytes, uint64_t* out_transfer_id);
/* Ends a transfer with CANCELLED; what it created is removed. Unknown IDs are ignored. */
osdrop_result osdrop_mesh_cancel_transfer(osdrop_mesh* mesh, uint64_t transfer_id);

/*
 * The shared clipboard (DEVPLAN, Phase 15). osdrop_mesh_clipboard_copied reports a copy on this
 * computer: the contents of its text, RTF, HTML and PNG formats (`count` of them, each format at
 * most once) and the absolute UTF-8 paths of copied files (`file_count`). It is announced to the
 * members this computer shares clipboards with, formats and sizes only (files once scanned), and
 * its contents are served from here. Writes the new clip ID to `*out_clip_id`.
 */
osdrop_result osdrop_mesh_clipboard_copied(osdrop_mesh* mesh,
                                           const osdrop_clipboard_content* contents, size_t count,
                                           const char* const* files, size_t file_count,
                                           uint64_t* out_clip_id);
/*
 * Fetches one format (TEXT, RTF, HTML or IMAGE) of another member's copy into memory; the result
 * arrives through content_received. It ends with TOO_LARGE beyond `max_bytes`.
 */
osdrop_result osdrop_mesh_fetch_content(osdrop_mesh* mesh, const uint8_t* device_id,
                                        const osdrop_object_ref* item, uint64_t max_bytes,
                                        uint64_t* out_transfer_id);

/*
 * Physical input on this computer, captured `age_us` microseconds ago: all of it, whether the
 * cursor is here or on another computer. Physical input while another computer controls this one
 * ends that control at once. Does not wait for the I/O thread.
 */
osdrop_result osdrop_mesh_input(osdrop_mesh* mesh, const osdrop_input* input, uint64_t age_us);
/* Brings the cursor home to where it left: `input_lost` 0 for the user's hotkey, 1 when the
 * platform lost its capture. */
osdrop_result osdrop_mesh_return_home(osdrop_mesh* mesh, uint8_t input_lost);
/* "Lock input here": while `locked` is 1, the cursor stays on the computer it is on. */
osdrop_result osdrop_mesh_lock_input(osdrop_mesh* mesh, uint8_t locked);
/*
 * Whether this computer can be controlled: 0 yes, 1 its screen is locked, 2 it is going to sleep,
 * 3 it may not inject input (a permission is missing). Other computers are refused with that
 * reason, and a computer controlling it is released.
 */
osdrop_result osdrop_mesh_set_unavailable(osdrop_mesh* mesh, uint8_t reason);
/* While this computer is controlled: where its cursor really is, when something else moved it. */
osdrop_result osdrop_mesh_cursor_moved(osdrop_mesh* mesh, int32_t x, int32_t y);

/* The user's input settings (DEVPLAN Phase 12). A new modifier mapping applies from the next
 * crossing. */
typedef struct osdrop_input_settings {
    /* Between a Mac and a PC: 0 every key as it is (⌘ is the Windows key), 1 Control and Command
     * swapped so shortcuts keep their place (⌘C copies on a PC). */
    uint8_t modifier_mapping;
    uint8_t immediate; /* 1: cross as soon as the cursor pushes past an edge */
    uint8_t
        crossing_modifiers; /* Enter modifier bits; crossing only while one is held; 0: always */
    uint32_t push_ms;       /* how long a push must last, at most 5000 */
} osdrop_input_settings;
osdrop_result osdrop_mesh_set_input_settings(osdrop_mesh* mesh,
                                             const osdrop_input_settings* settings);
/* The pointer speed while the cursor is on `device_id`, in thousandths of this computer's own:
 * 250 to 4000. */
osdrop_result osdrop_mesh_set_pointer_speed(osdrop_mesh* mesh, const uint8_t* device_id,
                                            uint32_t permille);
/* Caps Lock on this computer (0 or 1), reported whenever it changes while the cursor is home. */
osdrop_result osdrop_mesh_set_caps_lock(osdrop_mesh* mesh, uint8_t on);

/*
 * A drag began on this computer with these files and folders, or the files of a wanted drag of
 * promised files arrived: they go wherever the cursor carries the drag (docs/PROTOCOL.md, "Drag
 * messages"). `count` 0 when the drag carries nothing that can travel. Writes the drag's ID, 0
 * without items. INVALID_ARGUMENT for more than 1024 items or a relative path.
 */
osdrop_result osdrop_mesh_drag_started(osdrop_mesh* mesh, const osdrop_dragged_item* items,
                                       size_t count, uint32_t* out_drag_id);
/* A drag began on this computer with promised files, which exist only once the drag is dropped
 * (Photos): drag_wanted asks for them when another computer wants the drag. */
osdrop_result osdrop_mesh_drag_promised(osdrop_mesh* mesh);
/* This computer's drag ended, however it ended. */
osdrop_result osdrop_mesh_drag_stopped(osdrop_mesh* mesh);
/*
 * The held left button moves a window by its title bar: it goes wherever the cursor carries it
 * (docs/PROTOCOL.md, "Window drags"; window_taken). `owner_id` NULL: a window of this computer that
 * is not shared; otherwise the shown window `window_id` of that member.
 */
osdrop_result osdrop_mesh_window_drag_started(osdrop_mesh* mesh, const uint8_t* owner_id,
                                              uint32_t window_id);
osdrop_result osdrop_mesh_window_drag_stopped(osdrop_mesh* mesh);
/*
 * A window that was dragged here is in place, its title bar under `x`, `y`. If it is still held,
 * the left button goes down there: through `inject` while another computer controls this one;
 * otherwise `*out_press` is 1, and the caller presses it for the hand that holds it.
 */
osdrop_result osdrop_mesh_window_placed(osdrop_mesh* mesh, int32_t x, int32_t y,
                                        uint8_t* out_press);
/* The drag started for drag_arrived ended. */
osdrop_result osdrop_mesh_drop_finished(osdrop_mesh* mesh, uint32_t drag_id,
                                        osdrop_drag_outcome outcome);

/*
 * Sending files to one member without a drag (PROTOCOL.md "Sending files"). osdrop_mesh_send
 * offers `count` files and folders to the connected member `device_id` and sends them once they
 * are scanned; send_finished reports the end. INVALID_STATE when the member is not connected,
 * UNSUPPORTED_VERSION when its Osdrop is too old to take sends. osdrop_mesh_answer_send answers a
 * send_arrived, NOT_FOUND when that send is not waiting for an answer.
 */
osdrop_result osdrop_mesh_send(osdrop_mesh* mesh, const uint8_t* device_id,
                               const osdrop_dragged_item* items, size_t count,
                               uint64_t* out_send_id);
osdrop_result osdrop_mesh_answer_send(osdrop_mesh* mesh, const uint8_t* device_id, uint64_t send_id,
                                      osdrop_send_outcome outcome);

/*
 * Shared windows, on the computer the app runs on. osdrop_mesh_share_window shows a window on the
 * connected member `device_id`: INVALID_STATE when it is not connected, UNSUPPORTED_VERSION when
 * its Osdrop is too old, NOT_PERMITTED when it does not take this computer's windows, PEER_BUSY
 * when this computer shares as many as it can. Titles longer than 255 bytes are INVALID_STRING.
 * `grab`: where the user holds a window dragged there, in thousandths of its width (at most 1000)
 * from the left; NULL for a window that was not dragged.
 * The other three return NOT_FOUND for a window that is not shared (any more), except that
 * osdrop_mesh_send_window_frame copies the frame, returns at once and drops it then.
 */
osdrop_result osdrop_mesh_share_window(osdrop_mesh* mesh, const uint8_t* device_id,
                                       const osdrop_window_look* look, const char* app_name,
                                       const uint16_t* grab, uint32_t* out_window_id);
osdrop_result osdrop_mesh_update_window(osdrop_mesh* mesh, uint32_t window_id,
                                        const osdrop_window_look* look);
osdrop_result osdrop_mesh_send_window_frame(osdrop_mesh* mesh, uint32_t window_id,
                                            const osdrop_video_frame* frame);
osdrop_result osdrop_mesh_close_window(osdrop_mesh* mesh, uint32_t window_id,
                                       osdrop_window_close_reason reason);
/* The cursor the app shows over the window; call it whenever it may have changed. */
osdrop_result osdrop_mesh_set_window_cursor(osdrop_mesh* mesh, uint32_t window_id,
                                            osdrop_cursor_kind kind);
/* The icon of the window's app, once after sharing it: a PNG image of at most 32768 bytes and 256
 * pixels a side, otherwise VALUE_OUT_OF_RANGE. */
osdrop_result osdrop_mesh_set_window_icon(osdrop_mesh* mesh, uint32_t window_id, const uint8_t* png,
                                          size_t size);
/*
 * On the computer that shows the window: its input. osdrop_mesh_set_window_presence reports the
 * cursor and keyboard whenever they, or Caps Lock, change; osdrop_mesh_window_input an event
 * captured `age_us` ago (POINTER, KEY, BUTTON or SCROLL, in 1/16 pixel of the picture). Both return
 * at once; input for a window that is not shown (any more) is dropped.
 */
osdrop_result osdrop_mesh_set_window_presence(osdrop_mesh* mesh, const uint8_t* device_id,
                                              uint32_t window_id,
                                              const osdrop_window_presence* presence);
osdrop_result osdrop_mesh_window_input(osdrop_mesh* mesh, const uint8_t* device_id,
                                       uint32_t window_id, const osdrop_input* input,
                                       uint64_t age_us);
/* On the computer that shows the window: its user gave it this size, in points of the computer it
 * belongs to, 1 to 8192 a side. The size it gets comes with window_updated. */
osdrop_result osdrop_mesh_resize_window(osdrop_mesh* mesh, const uint8_t* device_id,
                                        uint32_t window_id, uint16_t width, uint16_t height);
/* On the computer that shows the window: give it back, or ask for a keyframe after the decoder
 * failed. NOT_FOUND for a window that is not shown (any more). `grab`: for DRAGGED, as in
 * osdrop_mesh_share_window; otherwise 0. */
osdrop_result osdrop_mesh_return_window(osdrop_mesh* mesh, const uint8_t* device_id,
                                        uint32_t window_id, osdrop_window_return_reason reason,
                                        uint16_t grab);
osdrop_result osdrop_mesh_request_window_keyframe(osdrop_mesh* mesh, const uint8_t* device_id,
                                                  uint32_t window_id);

/*
 * Pure and thread-safe: the problems of an arrangement, for the editor while the user drags.
 * Computers that are not placed are left out. Writes at most `capacity` problems and their number
 * to `*out_count`; BUFFER_TOO_SMALL when there are more.
 */
osdrop_result osdrop_layout_check(const osdrop_layout_computer* computers, size_t count,
                                  osdrop_layout_problem* out, size_t capacity, size_t* out_count);
/*
 * Pure and thread-safe, for Windows, where monitors with different scales share no logical
 * space: sets each monitor's frame x and y from the native rectangles and the frames' sizes (the
 * logical sizes). Monitors that touch in physical pixels touch in the result.
 */
osdrop_result osdrop_layout_derive_frames(osdrop_monitor* monitors, size_t count);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* OSDROP_OSDROP_H */
