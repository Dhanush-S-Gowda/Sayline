/* Only Flite's pronunciation lookup is used. Its source files also mention the
   synthesiser and the network; these stand-ins satisfy the linker and are
   never called by a lookup. */
#include "cst_val.h"
#include "cst_file.h"
#include "cst_item.h"
#include "cst_utterance.h"
#include "cst_lexicon.h"

/* Numbers, strings and lists need no entry here. */
const cst_val_def cst_val_defs[32] = {{0}};
const int cst_val_type_lexicon = 27;
const int cst_val_type_features = 45;

int cst_urlp(const char *url) { (void)url; return 0; }
cst_file cst_url_open(const char *url) { (void)url; return 0; }
const char *item_feat_string(const cst_item *i, const char *name) { (void)i; (void)name; return ""; }
cst_item *item_prev(const cst_item *i) { (void)i; return 0; }
cst_utterance *cmu_postlex(cst_utterance *u) { return u; }
