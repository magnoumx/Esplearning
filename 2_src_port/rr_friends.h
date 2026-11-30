/* rr_friends.h - friend whitelist.
 *
 * Names are stored as 32-bit FNV-1a hashes, lowercase, one per line in
 * friends.txt beside the config. Hashing keeps the file small and makes a
 * case/whitespace difference harmless; the collision space (2^32) is far
 * larger than any roster this tool sees.
 */
#ifndef RR_FRIENDS_H
#define RR_FRIENDS_H

#ifdef __cplusplus
extern "C" {
#endif

#define RR_FRIENDS_MAX 64

/* Load once at startup; safe to call again (reloads). */
void rr_friends_load(void);

/* 1 when the name is on the list. NULL/empty never matches. */
int rr_friend_matches(const char* name);

/* Add / remove by name. Returns 1 when the list changed; saves on success. */
int rr_friend_add(const char* name);
int rr_friend_remove(const char* name);

int  rr_friend_count(void);
/* 1-based index -> name hash, 0 when out of range. */
unsigned rr_friend_hash_at(int index);

#ifdef __cplusplus
}
#endif

#endif /* RR_FRIENDS_H */
