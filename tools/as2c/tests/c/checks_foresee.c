/* what a game will ask for next, from what a play asked for (flash/foresee.h) */
#include "flash/foresee.h"

static char foreseeTold[400];
static void foresee_tell(const char *line)
{
	strcat(strcat(foreseeTold, line), ",");
}

static int foresee_step(const char *asked, const char *want)
{
	foreseeTold[0] = 0;
	if (asked != NULL) {
		Foresee_asked(asked);
	} else {
		Foresee_begin();
	}
	if (strcmp(foreseeTold, want) != 0) {
		printf("%s: told \"%s\", not \"%s\"\n", asked != NULL ? asked : "the start", foreseeTold, want);
		return 1;
	}
	return 0;
}

/* @foresee: the first file of a scene tells the files of the next one, once; the way back, another play and a file nobody knows */
static int check_foresee(int argc, char **argv)
{
	(void)argc, (void)argv;
	static const char text[] = "menu\r\n@system 8\ncursor\n\nmap\n@system 64\n\nlevel\ntiles\nmenu\n--\nmenu\n\nshop\n";
	int bad = 0;
	bad += Foresee_learn("", 0, foresee_tell) || Foresee_learn("\n\n--\n", 5, foresee_tell);
	bad += !Foresee_learn(text, sizeof text - 1, foresee_tell);
	bad += foresee_step(NULL, "menu,@system 8,cursor,");
	bad += foresee_step("menu", "map,@system 64,");
	bad += foresee_step("cursor", "");
	bad += foresee_step("menu", "");
	bad += foresee_step("unknown", "");
	bad += foresee_step("@system 64", "level,tiles,menu,"); /* (one of a scene is enough, whichever comes first) */
	bad += foresee_step("map", "");
	bad += foresee_step("menu", ""); /* the nearest one after it: the level's, the play's last scene */
	bad += foresee_step("shop", "");
	bad += foresee_step("cursor", "map,@system 64,"); /* back at the first */
	Foresee_forget();
	bad += foresee_step("menu", "");
	if (!bad) {
		printf("ok\n");
	}
	return bad;
}
