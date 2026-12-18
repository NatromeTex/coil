#include "coil/ast.h"

typedef struct {
    FILE *out;
    const SourceFile *src;
} Dumper;

static void indent(Dumper *d, int depth) {
    for (int i = 0; i < depth; i++) fputs("  ", d->out);
}

static void end_line(Dumper *d, Span span) {
    SrcLoc loc = source_loc(d->src, span.offset);
    fprintf(d->out, " @%u:%u\n", loc.line, loc.col);
}

static void print_qualname(Dumper *d, const QualName *q) {
    for (size_t i = 0; i < q->count; i++) {
        fprintf(d->out, "%s" SV_FMT, i ? "." : "", SV_ARG(q->parts[i]));
    }
    if (q->count == 0) fputs("<error>", d->out);
}

static void print_type(Dumper *d, const TypeRef *t) {
    if (!t) {
        fputs("void", d->out);
        return;
    }
    print_qualname(d, &t->name);
    if (t->diamond) fputs("<>", d->out);
    if (t->arg_count) {
        fputc('<', d->out);
        for (size_t i = 0; i < t->arg_count; i++) {
            if (i) fputs(", ", d->out);
            print_type(d, t->args[i]);
        }
        fputc('>', d->out);
    }
    for (unsigned i = 0; i < t->dims; i++) fputs("[]", d->out);
}

static void print_modifiers(Dumper *d, unsigned mods) {
    static const struct {
        unsigned bit;
        const char *name;
    } names[] = {
        {MOD_PUBLIC, "public"},       {MOD_PRIVATE, "private"}, {MOD_PROTECTED, "protected"},
        {MOD_STATIC, "static"},       {MOD_FINAL, "final"},     {MOD_ABSTRACT, "abstract"},
        {MOD_DEFAULT, "default"},     {MOD_SYNCHRONIZED, "synchronized"},
    };
    if (!mods) return;
    fputs(" [", d->out);
    bool first = true;
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
        if (mods & names[i].bit) {
            fprintf(d->out, "%s%s", first ? "" : " ", names[i].name);
            first = false;
        }
    }
    fputc(']', d->out);
}

static void dump_expr(Dumper *d, const Expr *e, int depth);
static void dump_stmt(Dumper *d, const Stmt *s, int depth);
static void dump_class(Dumper *d, const ClassDecl *c, int depth);
static void dump_switch(Dumper *d, const SwitchBody *sw, int depth);

static void label(Dumper *d, const char *text, Span span, int depth) {
    indent(d, depth);
    fputs(text, d->out);
    end_line(d, span);
}

static void label_end(Dumper *d, const char *text, Span span) {
    fputs(text, d->out);
    end_line(d, span);
}

static void dump_exprs(Dumper *d, const ExprList *list, int depth) {
    for (size_t i = 0; i < list->count; i++) dump_expr(d, list->items[i], depth);
}

static void dump_expr(Dumper *d, const Expr *e, int depth) {
    FILE *out = d->out;
    indent(d, depth);
    switch (e->kind) {
    case EXPR_ERROR: fputs("Error", out); break;
    case EXPR_INT: fprintf(out, "Int " SV_FMT, SV_ARG(e->as.literal)); break;
    case EXPR_FLOAT: fprintf(out, "Float " SV_FMT, SV_ARG(e->as.literal)); break;
    case EXPR_STRING: fprintf(out, "String " SV_FMT, SV_ARG(e->as.literal)); break;
    case EXPR_CHAR: fprintf(out, "Char " SV_FMT, SV_ARG(e->as.literal)); break;
    case EXPR_BOOL: fprintf(out, "Bool %s", e->as.boolean ? "true" : "false"); break;
    case EXPR_NULL: fputs("Null", out); break;
    case EXPR_THIS: fputs("This", out); break;
    case EXPR_NAME: fprintf(out, "Name " SV_FMT, SV_ARG(e->as.name)); break;
    case EXPR_MEMBER: fprintf(out, "Member " SV_FMT, SV_ARG(e->as.member.name)); break;
    case EXPR_CLASS_LIT: fputs("ClassLit", out); break;
    case EXPR_CALL: fputs("Call", out); break;
    case EXPR_INDEX: fputs("Index", out); break;
    case EXPR_NEW:
        fputs("New ", out);
        print_type(d, e->as.new_obj.type);
        break;
    case EXPR_UNARY: fprintf(out, "Unary %s", token_kind_desc(e->as.unary.op)); break;
    case EXPR_BINARY: fprintf(out, "Binary %s", token_kind_desc(e->as.binary.op)); break;
    case EXPR_ASSIGN:
        if (e->as.assign.step) {
            fprintf(out, "%s %s", e->as.assign.postfix ? "Postfix" : "Prefix", token_kind_desc(e->as.assign.step));
        } else {
            fputs("Assign", out);
        }
        break;
    case EXPR_COND: fputs("Conditional", out); break;
    case EXPR_SUPER: fputs("Super", out); break;
    case EXPR_INSTANCEOF:
        fputs("InstanceOf ", out);
        print_type(d, e->as.instanceof_.type);
        if (e->as.instanceof_.binding.len) fprintf(out, " " SV_FMT, SV_ARG(e->as.instanceof_.binding));
        break;
    case EXPR_CAST:
        fputs("Cast ", out);
        print_type(d, e->as.cast.type);
        break;
    case EXPR_LAMBDA:
        fputs("Lambda (", out);
        for (size_t i = 0; i < e->as.lambda.param_count; i++) {
            const LambdaParam *lp = &e->as.lambda.params[i];
            if (i) fputs(", ", out);
            if (lp->type) {
                print_type(d, lp->type);
                fputc(' ', out);
            }
            fprintf(out, SV_FMT, SV_ARG(lp->name));
        }
        fputc(')', out);
        break;
    case EXPR_METHOD_REF:
        if (e->as.mref.name.len) {
            fprintf(out, "MethodRef " SV_FMT, SV_ARG(e->as.mref.name));
        } else {
            fputs("MethodRef new", out);
        }
        break;
    case EXPR_SWITCH: fputs("SwitchExpr", out); break;
    case EXPR_NEW_ARRAY:
        fputs("NewArray ", out);
        print_type(d, e->as.new_array.elem);
        fprintf(out, " dims %u", e->as.new_array.dims);
        break;
    case EXPR_ARRAY_INIT: fputs("ArrayInit", out); break;
    }
    end_line(d, e->span);

    switch (e->kind) {
    case EXPR_MEMBER: dump_expr(d, e->as.member.object, depth + 1); break;
    case EXPR_CLASS_LIT: dump_expr(d, e->as.class_lit.type, depth + 1); break;
    case EXPR_CALL:
        dump_expr(d, e->as.call.callee, depth + 1);
        dump_exprs(d, &e->as.call.args, depth + 1);
        break;
    case EXPR_INDEX:
        dump_expr(d, e->as.index.object, depth + 1);
        dump_expr(d, e->as.index.index, depth + 1);
        break;
    case EXPR_THIS:
        if (e->as.this_.qual) dump_expr(d, e->as.this_.qual, depth + 1);
        break;
    case EXPR_NEW:
        if (e->as.new_obj.outer) dump_expr(d, e->as.new_obj.outer, depth + 1);
        dump_exprs(d, &e->as.new_obj.args, depth + 1);
        if (e->as.new_obj.body) dump_class(d, e->as.new_obj.body, depth + 1);
        break;
    case EXPR_SWITCH: dump_switch(d, e->as.switch_, depth + 1); break;
    case EXPR_NEW_ARRAY:
        dump_exprs(d, &e->as.new_array.sizes, depth + 1);
        if (e->as.new_array.init) dump_expr(d, e->as.new_array.init, depth + 1);
        break;
    case EXPR_ARRAY_INIT: dump_exprs(d, &e->as.array_init, depth + 1); break;
    case EXPR_UNARY: dump_expr(d, e->as.unary.operand, depth + 1); break;
    case EXPR_BINARY:
        dump_expr(d, e->as.binary.lhs, depth + 1);
        dump_expr(d, e->as.binary.rhs, depth + 1);
        break;
    case EXPR_COND:
        dump_expr(d, e->as.cond.cond, depth + 1);
        dump_expr(d, e->as.cond.then, depth + 1);
        dump_expr(d, e->as.cond.else_, depth + 1);
        break;
    case EXPR_ASSIGN:
        if (e->as.assign.step) {
            dump_expr(d, e->as.assign.target, depth + 1);
            break;
        }
        if (!e->as.assign.compound) dump_expr(d, e->as.assign.target, depth + 1);
        dump_expr(d, e->as.assign.value, depth + 1);
        break;
    case EXPR_INSTANCEOF: dump_expr(d, e->as.instanceof_.object, depth + 1); break;
    case EXPR_CAST: dump_expr(d, e->as.cast.operand, depth + 1); break;
    case EXPR_LAMBDA:
        if (e->as.lambda.expr) dump_expr(d, e->as.lambda.expr, depth + 1);
        if (e->as.lambda.block) dump_stmt(d, e->as.lambda.block, depth + 1);
        break;
    case EXPR_METHOD_REF: dump_expr(d, e->as.mref.object, depth + 1); break;
    case EXPR_SUPER:
        if (e->as.super_.qual) dump_expr(d, e->as.super_.qual, depth + 1);
        break;
    default: break;
    }
}

static void dump_switch(Dumper *d, const SwitchBody *sw, int depth) {
    dump_expr(d, sw->selector, depth);
    for (size_t i = 0; i < sw->case_count; i++) {
        const SwitchCase *c = &sw->cases[i];
        indent(d, depth);
        fputs(c->label_count ? "Case" : "Default", d->out);
        if (c->label_count && c->is_default) fputs(" default", d->out);
        fputs(sw->arrow ? " ->" : " :", d->out);
        end_line(d, c->span);
        for (size_t k = 0; k < c->label_count; k++) dump_expr(d, c->labels[k], depth + 1);
        dump_stmt(d, c->body, depth + 1);
    }
}

static void dump_stmt(Dumper *d, const Stmt *s, int depth) {
    FILE *out = d->out;
    indent(d, depth);
    switch (s->kind) {
    case STMT_BLOCK:
        fputs("Block", out);
        end_line(d, s->span);
        for (size_t i = 0; i < s->as.block.count; i++) dump_stmt(d, s->as.block.items[i], depth + 1);
        break;
    case STMT_VAR:
        fprintf(out, "Var " SV_FMT " : ", SV_ARG(s->as.var.name));
        print_type(d, s->as.var.type);
        if (s->as.var.is_final) fputs(" [final]", out);
        end_line(d, s->span);
        if (s->as.var.init) dump_expr(d, s->as.var.init, depth + 1);
        break;
    case STMT_EXPR:
        fputs("ExprStmt", out);
        end_line(d, s->span);
        dump_expr(d, s->as.expr, depth + 1);
        break;
    case STMT_IF:
        fputs("If", out);
        end_line(d, s->span);
        dump_expr(d, s->as.if_.cond, depth + 1);
        dump_stmt(d, s->as.if_.then_branch, depth + 1);
        if (s->as.if_.else_branch) {
            label(d, "Else", s->as.if_.else_branch->span, depth + 1);
            dump_stmt(d, s->as.if_.else_branch, depth + 2);
        }
        break;
    case STMT_WHILE:
        fputs("While", out);
        end_line(d, s->span);
        dump_expr(d, s->as.while_.cond, depth + 1);
        dump_stmt(d, s->as.while_.body, depth + 1);
        break;
    case STMT_FOR:
        fputs("For", out);
        end_line(d, s->span);
        if (s->as.for_.init) {
            label(d, "Init", s->as.for_.init->span, depth + 1);
            dump_stmt(d, s->as.for_.init, depth + 2);
        }
        if (s->as.for_.cond) {
            label(d, "Cond", s->as.for_.cond->span, depth + 1);
            dump_expr(d, s->as.for_.cond, depth + 2);
        }
        if (s->as.for_.update) {
            label(d, "Update", s->as.for_.update->span, depth + 1);
            dump_expr(d, s->as.for_.update, depth + 2);
        }
        dump_stmt(d, s->as.for_.body, depth + 1);
        break;
    case STMT_FOREACH:
        fputs("ForEach", out);
        end_line(d, s->span);
        dump_stmt(d, s->as.foreach.var, depth + 1);
        dump_expr(d, s->as.foreach.iterable, depth + 1);
        dump_stmt(d, s->as.foreach.body, depth + 1);
        break;
    case STMT_RETURN:
        fputs("Return", out);
        end_line(d, s->span);
        if (s->as.ret) dump_expr(d, s->as.ret, depth + 1);
        break;
    case STMT_BREAK:
    case STMT_CONTINUE:
        fputs(s->kind == STMT_BREAK ? "Break" : "Continue", out);
        if (s->as.jump.label.len) fprintf(out, " " SV_FMT, SV_ARG(s->as.jump.label));
        end_line(d, s->span);
        break;
    case STMT_DO:
        label_end(d, "Do", s->span);
        dump_stmt(d, s->as.do_.body, depth + 1);
        dump_expr(d, s->as.do_.cond, depth + 1);
        break;
    case STMT_SWITCH:
        label_end(d, "Switch", s->span);
        dump_switch(d, s->as.switch_, depth + 1);
        break;
    case STMT_LABELED:
        fprintf(out, "Labeled " SV_FMT, SV_ARG(s->as.labeled.name));
        end_line(d, s->span);
        dump_stmt(d, s->as.labeled.body, depth + 1);
        break;
    case STMT_YIELD:
        label_end(d, "Yield", s->span);
        dump_expr(d, s->as.yielded, depth + 1);
        break;
    case STMT_THROW:
        label_end(d, "Throw", s->span);
        dump_expr(d, s->as.thrown, depth + 1);
        break;
    case STMT_TRY:
        label_end(d, "Try", s->span);
        for (size_t i = 0; i < s->as.try_.resource_count; i++) {
            label(d, "Resource", s->as.try_.resources[i]->span, depth + 1);
            dump_stmt(d, s->as.try_.resources[i], depth + 2);
        }
        dump_stmt(d, s->as.try_.body, depth + 1);
        for (size_t i = 0; i < s->as.try_.catch_count; i++) {
            const CatchClause *c = &s->as.try_.catches[i];
            indent(d, depth + 1);
            fprintf(out, "Catch " SV_FMT " : ", SV_ARG(c->name));
            for (size_t k = 0; k < c->type_count; k++) {
                if (k) fputs(" | ", out);
                print_type(d, c->types[k]);
            }
            if (c->is_final) fputs(" [final]", out);
            end_line(d, c->span);
            dump_stmt(d, c->body, depth + 2);
        }
        break;
    }
}

static void dump_annotations(Dumper *d, const Annotation *a, size_t count, int depth) {
    for (size_t i = 0; i < count; i++) {
        indent(d, depth);
        fputs("Annotation ", d->out);
        print_qualname(d, &a[i].name);
        end_line(d, a[i].span);
        for (size_t j = 0; j < a[i].arg_count; j++) {
            const AnnotationArg *arg = &a[i].args[j];
            indent(d, depth + 1);
            fputs("Arg", d->out);
            if (arg->name.len) fprintf(d->out, " " SV_FMT, SV_ARG(arg->name));
            end_line(d, arg->span);
            dump_expr(d, arg->value, depth + 2);
        }
    }
}

static void dump_type_params(Dumper *d, const TypeParam *tp, size_t n) {
    if (!n) return;
    fputs(" <", d->out);
    for (size_t i = 0; i < n; i++) {
        fprintf(d->out, "%s" SV_FMT, i ? ", " : "", SV_ARG(tp[i].name));
        for (size_t k = 0; k < tp[i].bound_count; k++) {
            fputs(k ? " & " : " extends ", d->out);
            print_type(d, tp[i].bounds[k]);
        }
    }
    fputc('>', d->out);
}

static void dump_member(Dumper *d, const Member *m, int depth) {
    if (m->kind == MEMBER_CLASS) {
        dump_class(d, m->nested, depth);
        return;
    }
    indent(d, depth);
    if (m->kind == MEMBER_CONSTRUCTOR) {
        fprintf(d->out, "Constructor " SV_FMT "%s", SV_ARG(m->name), m->compact ? " (compact)" : "");
    } else {
        fprintf(d->out, "%s " SV_FMT " : ", m->kind == MEMBER_METHOD ? "Method" : "Field",
                SV_ARG(m->name));
        print_type(d, m->type);
    }
    dump_type_params(d, m->tparams, m->tparam_count);
    print_modifiers(d, m->modifiers);
    for (size_t i = 0; i < m->throws_count; i++) {
        fputs(i ? ", " : " throws ", d->out);
        print_type(d, m->throws[i]);
    }
    if (m->kind != MEMBER_FIELD && !m->body) fputs(" (no body)", d->out);
    end_line(d, m->span);
    dump_annotations(d, m->annotations, m->annotation_count, depth + 1);
    if (m->kind == MEMBER_FIELD) {
        if (m->init) dump_expr(d, m->init, depth + 1);
        return;
    }
    for (size_t i = 0; i < m->param_count; i++) {
        const Param *prm = &m->params[i];
        indent(d, depth + 1);
        fprintf(d->out, "Param " SV_FMT " : ", SV_ARG(prm->name));
        print_type(d, prm->type);
        if (prm->is_varargs) fputs("...", d->out);
        if (prm->is_final) fputs(" [final]", d->out);
        end_line(d, prm->span);
        dump_annotations(d, prm->annotations, prm->annotation_count, depth + 2);
    }
    if (m->body) dump_stmt(d, m->body, depth + 1);
}

void ast_dump(FILE *out, const CompilationUnit *unit) {
    Dumper d = {out, unit->src};
    fprintf(out, "CompilationUnit %s\n", unit->src->path);
    if (unit->header_kind != HEADER_NONE) {
        indent(&d, 1);
        fputs(unit->header_kind == HEADER_ENTRY ? "Entry " : "Module ", out);
        print_qualname(&d, &unit->header);
        end_line(&d, unit->header_span);
    }
    for (size_t i = 0; i < unit->import_count; i++) {
        indent(&d, 1);
        fputs("Import ", out);
        print_qualname(&d, &unit->imports[i].name);
        end_line(&d, unit->imports[i].span);
    }
    for (size_t i = 0; i < unit->class_count; i++) dump_class(&d, &unit->classes[i], 1);
}

static void dump_class(Dumper *d, const ClassDecl *c, int depth) {
    static const char *const kinds[] = {"Class", "Interface", "Enum", "Record"};
    FILE *out = d->out;
    indent(d, depth);
    if (c->anonymous) {
        fputs("AnonymousClass", out);
    } else {
        fprintf(out, "%s " SV_FMT, kinds[c->kind], SV_ARG(c->name));
    }
    dump_type_params(d, c->tparams, c->tparam_count);
    for (size_t k = 0; k < c->extend_count; k++) {
        fputs(k ? ", " : " extends ", out);
        print_type(d, c->extends[k]);
    }
    for (size_t k = 0; k < c->implement_count; k++) {
        fputs(k ? ", " : c->kind == CLASS_INTERFACE ? " extends " : " implements ", out);
        print_type(d, c->implements[k]);
    }
    print_modifiers(d, c->modifiers);
    end_line(d, c->span);
    dump_annotations(d, c->annotations, c->annotation_count, depth + 1);
    for (size_t k = 0; k < c->component_count; k++) {
        const Param *prm = &c->components[k];
        indent(d, depth + 1);
        fprintf(out, "Component " SV_FMT " : ", SV_ARG(prm->name));
        print_type(d, prm->type);
        end_line(d, prm->span);
    }
    for (size_t k = 0; k < c->constant_count; k++) {
        const EnumConstant *ec = &c->constants[k];
        indent(d, depth + 1);
        fprintf(out, "Constant " SV_FMT, SV_ARG(ec->name));
        end_line(d, ec->span);
        dump_exprs(d, &ec->args, depth + 2);
    }
    for (size_t j = 0; j < c->member_count; j++) dump_member(d, &c->members[j], depth + 1);
}
