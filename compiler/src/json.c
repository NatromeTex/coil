#include "coil/json.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* A property before it is known whether it can be read or written: what
 * belongs to the name that the code gives it. */
typedef struct {
    char name[256];
    const FieldSym *field;
    const MethodSym *getter, *setter;
} Raw;

typedef struct {
    Raw *items;
    size_t len;
} RawList;

/* A method's annotations; without any, those of the method it overrides. */
static const JsonInfo *method_info(const MethodSym *m) {
    const MethodSym *o = m;
    while (!o->json.given && o->overrides) o = o->overrides;
    return &o->json;
}

static bool getter_shape(const MethodSym *m) { return !m->param_count && m->ret.kind != TY_VOID; }

bool json_accessor_shape(const MethodSym *m) {
    return !(m->modifiers & MOD_STATIC) && (getter_shape(m) || m->param_count == 1);
}

/* The property a getter or setter stands for: getUserName -> userName,
 * getURL -> url. With @JsonProperty any name and access will do. */
static bool accessor_name(const MethodSym *m, bool setter, char *buf, size_t cap) {
    if (m->kind != MK_USER && m->kind != (setter ? MK_SETTER : MK_GETTER)) return false;
    if ((m->modifiers & MOD_STATIC) || (setter ? m->param_count != 1 : !getter_shape(m))) return false;
    bool named = method_info(m)->property;
    if (!named && !(m->modifiers & MOD_PUBLIC)) return false;
    StrView n = m->name;
    size_t skip = 0;
    if (n.len > 3 && memcmp(n.ptr, setter ? "set" : "get", 3) == 0) skip = 3;
    else if (!setter && n.len > 2 && memcmp(n.ptr, "is", 2) == 0 && m->ret.kind == TY_BOOL) skip = 2;
    if (skip && !(n.ptr[skip] >= 'A' && n.ptr[skip] <= 'Z')) skip = 0;
    if ((!skip && !named) || n.len - skip + 1 > cap) return false;
    if (!setter && n.len == 8 && memcmp(n.ptr, "getClass", 8) == 0) return false;
    memcpy(buf, n.ptr + skip, n.len - skip);
    buf[n.len - skip] = '\0';
    for (size_t i = 0; skip && buf[i] >= 'A' && buf[i] <= 'Z'; i++) buf[i] = (char)(buf[i] - 'A' + 'a');
    return true;
}

/* The visible method of c for a property: an annotated one, else the first. */
static const MethodSym *find_accessor(const ClassSym *c, const char *name, bool setter) {
    const MethodSym *found = NULL;
    for (size_t k = 0; k < c->vis_count; k++) {
        char buf[256];
        const MethodSym *m = c->vis[k];
        if (!accessor_name(m, setter, buf, sizeof buf) || strcmp(buf, name) != 0) continue;
        if (!found || (method_info(m)->property && !method_info(found)->property)) found = m;
    }
    return found;
}

static Raw *raw_of(RawList *list, const ClassSym *c, const char *name) {
    for (size_t i = 0; i < list->len; i++) {
        if (strcmp(list->items[i].name, name) == 0) return &list->items[i];
    }
    list->items = xrealloc(list->items, (list->len + 1) * sizeof *list->items);
    Raw *r = &list->items[list->len++];
    memset(r, 0, sizeof *r);
    snprintf(r->name, sizeof r->name, "%s", name);
    r->getter = find_accessor(c, name, false);
    r->setter = find_accessor(c, name, true);
    return r;
}

static void add_methods(RawList *list, const ClassSym *c, const ClassSym *owner) {
    for (size_t k = 0; k < c->vis_count; k++) {
        char buf[256];
        if (owner && c->vis[k]->owner != owner) continue;
        for (int setter = 0; setter < 2; setter++) {
            if (accessor_name(c->vis[k], setter, buf, sizeof buf)) raw_of(list, c, buf);
        }
    }
}

/* The superclasses of c, the root first, then c itself. */
static size_t class_chain(const ClassSym *c, const ClassSym **out, size_t cap, size_t n) {
    for (size_t i = 0; i < c->superclass_count; i++) n = class_chain(c->supers[i].cls, out, cap, n);
    for (size_t i = 0; i < n; i++) {
        if (out[i] == c) return n;
    }
    if (n < cap) out[n++] = c;
    return n;
}

JsonProp *json_properties(const ClassSym *c, bool reading, size_t *count) {
    /* Superclasses' properties come first; of each class, those with a field
     * in field order, then the others; last, interfaces' default methods. */
    const ClassSym *chain[64];
    size_t n = class_chain(c, chain, 64, 0);
    RawList raw = {0};
    for (size_t i = 0; i < n; i++) {
        for (size_t k = 0; k < chain[i]->field_count; k++) {
            const FieldSym *f = chain[i]->fields[k];
            if ((f->modifiers & MOD_STATIC) || f->autowired || f->shared || f->is_logger) continue;
            char name[256];
            snprintf(name, sizeof name, SV_FMT, SV_ARG(f->name));
            raw_of(&raw, c, name)->field = f; /* it hides the superclass's */
        }
        add_methods(&raw, c, chain[i]);
    }
    add_methods(&raw, c, NULL);

    JsonProp *props = xcalloc(raw.len + 1, sizeof *props);
    *count = 0;
    for (size_t i = 0; i < raw.len; i++) {
        const Raw *r = &raw.items[i];
        static const JsonInfo none = {0};
        const JsonInfo *field = r->field ? &r->field->json : &none, *getter = r->getter ? method_info(r->getter) : &none,
                       *setter = r->setter ? method_info(r->setter) : &none;
        const JsonInfo *all[] = {field, getter, setter};
        JsonProp p = {0};
        const char *name = NULL;
        bool ignored = false, kept = false, read_only = false, write_only = false;
        for (size_t k = 0; k < 3; k++) {
            ignored = ignored || all[k]->ignore;
            kept = kept || (all[k]->property && !all[k]->ignore);
            read_only = read_only || all[k]->read_only;
            write_only = write_only || all[k]->write_only;
            if (!name) name = all[k]->name;
            if (!p.alias_count) {
                p.aliases = all[k]->aliases;
                p.alias_count = all[k]->alias_count;
            }
        }
        /* @JsonIgnore on one of them leaves out the property, unless another
         * has @JsonProperty: then only the ignored ones. */
        if ((ignored && !kept) || (reading ? read_only : write_only)) continue;
        /* A record's components are its properties, as Jackson has them. */
        bool component = c->is_record && r->field && r->field->decl && r->field->decl->synthetic;
        p.method = component ? NULL : reading ? r->setter : r->getter;
        if ((reading ? setter : getter)->ignore) p.method = NULL;
        if (!p.method && r->field && !field->ignore &&
            ((r->field->modifiers & MOD_PUBLIC) || field->property || component) &&
            !(reading && (r->field->modifiers & MOD_FINAL) && !component)) {
            p.field = r->field;
        }
        if (!p.method && !p.field) continue;
        p.name = xstrdup(name ? name : r->name);
        props[(*count)++] = p;
    }
    free(raw.items);
    return props;
}

void json_free(JsonProp *props, size_t count) {
    for (size_t i = 0; i < count; i++) free(props[i].name);
    free(props);
}
