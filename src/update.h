/* update.c: which newer copy to take, and when it has earned its place. */
#ifndef PS5_THEME_UPDATE_H
#define PS5_THEME_UPDATE_H

int  update_check(int start);          /* a newer copy in a payload folder: started (1), or only told about, once */
/* This copy is about to take over from an older one (its version, or -1): 0, or -1 when it was started before and
   didn't prove itself, so the older one stays. */
int  update_trial_begins(int running);
void update_trial_ends(void);          /* this copy didn't fail: stopped on request, or it never took over */

#endif
