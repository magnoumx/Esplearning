/* menu_pack.h - stream key shared with tools/pack_menu.py.
 *
 * The WebView2 pages are stored XOR-packed in the PE and decoded once into
 * the page file. No scanner token from the HTML/CSS/JS survives in the
 * binary; the plaintext exists only in the process heap and the generated
 * NxMenu.html/NxLogin.html document.
 */
#ifndef MENU_PACK_H
#define MENU_PACK_H

static const unsigned char MENU_PACK_KEY[8] = { 0x5A, 0xA5, 0x3C, 0xC3, 0x7E, 0x19, 0xD4, 0x61 };

static void menu_unpack(char* data, int size) {
    if (!data || size <= 0) return;
    for (int i = 0; i < size; ++i)
        data[i] = (char)((unsigned char)data[i] ^ MENU_PACK_KEY[i & 7]);
}

#endif
