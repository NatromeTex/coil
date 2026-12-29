#ifndef COIL_SEMA_H
#define COIL_SEMA_H

#include "coil/ast.h"
#include "coil/common.h"
#include "coil/diag.h"
#include "coil/query.h"

/* Semantic analysis over a whole project: packages and file layout, imports,
 * annotations, name resolution and type checking. It annotates the syntax
 * trees in place (Expr.type / ref / sym / value) for codegen. */

/* @CrossOrigin's arguments: origins, originPatterns, methods, allowedHeaders, exposedHeaders. */
enum { CORS_ORIGINS, CORS_PATTERNS, CORS_METHODS, CORS_HEADERS, CORS_EXPOSED, CORS_LISTS };
typedef struct CorsSpec {
    const char **lists[CORS_LISTS];
    size_t counts[CORS_LISTS];
    int credentials; /* allowCredentials: 1, 0, or -1 if not given */
    int64_t max_age; /* -1 if not given */
} CorsSpec;

typedef struct FileScope FileScope;

/* One constraint of coil.validation, checked and folded. */
typedef struct {
    const char *code;    /* "Size" */
    const char *cpp;     /* the ::coil::validation object: "Size(1, 5)"; NULL: a Pattern */
    const char *regex;
    const char *message; /* with {min} and the like filled in */
} Constraint;

/* What @Valid and constraints ask of a field, getter or parameter. */
typedef struct {
    const Annotation **anns; /* the constraints */
    size_t ann_count;
    const Annotation *valid_ann; /* @Valid, or @Validated on a parameter */
    Constraint *items;
    size_t count;
} Checks;

/* @ResponseStatus, folded. */
typedef struct {
    const Annotation *ann;
    const char *cpp; /* the status, a C++ expression; NULL: none */
    const char *reason; /* NULL: none */
} StatusSpec;

/* @JsonIgnore, @JsonProperty and @JsonAlias of a field or method. */
typedef struct {
    const Annotation *ignore_ann, *property_ann, *alias_ann;
    bool given;    /* any of them */
    bool ignore;
    bool property; /* @JsonProperty: it counts even if it isn't public */
    const char *name; /* @JsonProperty's, or NULL */
    bool read_only, write_only; /* its access */
    const char **aliases;
    size_t alias_count;
} JsonInfo;

/* Where an injection point (an @Autowired field, a parameter of a bean's
 * constructor or of a @Bean method) gets its bean: resolved per application. */
typedef struct {
    const char *bean;   /* the bean's name; NULL: not resolved (no application) */
    Type type;          /* how the bean is stored: its class, or its @Bean method's return type */
    const char *value;  /* a parameter's @Value text, folded; then `bean` is NULL */
    const Annotation *qualifier_ann; /* @Qualifier("name") */
    const char *qualifier;           /* its folded name */
    const Annotation *value_ann;     /* a parameter's @Value */
    const char *builtin;  /* what the container makes for it (HttpSecurity, ...): a C++ expression */
    const struct BeanDef *choices; /* @Profile decides which of these it is; then `bean` is NULL */
    size_t choice_count;
} Wire;

/* A bean of an application's context: a scanned class, or a @Bean method's result. */
typedef struct BeanDef {
    const char *name;
    ClassSym *cls;      /* the class, or the @Configuration class of `factory` */
    MethodSym *factory; /* a @Bean method; NULL for a class */
    Type type;          /* how it is stored */
    bool primary;       /* @Primary */
    const char *profile; /* @Profile, the class's and the method's: an expression, or NULL */
    int visit;          /* dependency-cycle state */
} BeanDef;

/* A relation of an entity's field to other entities. */
typedef enum {
    REL_NONE,
    REL_TO_ONE, /* @ManyToOne, @OneToOne: `column` holds the other's id */
    REL_ONE_TO_MANY,
    REL_MANY_TO_MANY,
} RelationKind;

enum { CASCADE_PERSIST = 1, CASCADE_MERGE = 2, CASCADE_REMOVE = 4 }; /* as ::coil::data::Cascade */

/* The class annotations of LIB_ENTITY_CLASS. */
enum { EA_EMBEDDABLE, EA_MAPPED_SUPERCLASS, EA_INHERITANCE, EA_DISCRIMINATOR_COLUMN, EA_DISCRIMINATOR_VALUE, EA_COUNT };

typedef enum { INHERIT_NONE, INHERIT_SINGLE_TABLE, INHERIT_JOINED, INHERIT_TABLE_PER_CLASS } InheritanceKind;

/* A @UniqueConstraint or @Index of a table. */
typedef struct {
    const char *name; /* given, or made from the table and columns */
    const char **columns;
    bool *descending;
    size_t column_count;
    bool unique;
    bool constraint; /* a @UniqueConstraint, not an @Index */
    Span span;
    const FileScope *file; /* that of the span */
} TableIndex;

struct FieldSym {
    StrView name;
    Type type;
    unsigned modifiers; /* MOD_* */
    bool is_logger;     /* the implicit `log` added by @Logger */
    const Member *decl; /* NULL for the logger */
    ClassSym *owner;
    size_t index;       /* declaration order within owner */
    /* Static fields this static field's initializer reads (for init order). */
    FieldSym **deps;
    size_t dep_count;
    size_t dep_cap;
    int visit; /* ordering state */
    bool renamed; /* C++ name differs: a generated getter took the name */
    const Annotation *value_ann; /* @Value("...") */
    const char *value_text;      /* its folded constant string */
    bool autowired;              /* @Autowired: shares the container's bean */
    bool shared;                 /* set by a constructor from a shared parameter: shares that bean */
    Wire wire;                   /* @Autowired: its bean */
    const Annotation *mock_ann;  /* @MockBean: autowired, and its bean is a mock */
    bool changes;                /* a method other than constructors and @PostConstruct can change it */
    const char *const_text;      /* library String constants (MediaType): the value */
    /* Entities (coil.data): the annotations, and the column they describe. */
    const Annotation *id_ann, *generated_ann, *column_ann, *transient_ann;
    const char *column;          /* its name; NULL: not stored */
    const char *column_type;     /* a ::coil::data::ColumnType: "String", "Int", ... */
    int64_t column_length;
    bool column_nullable;
    bool column_unique;
    const Annotation *relation_ann, *join_column_ann, *join_table_ann;
    RelationKind relation;
    ClassSym *target;            /* the other entity */
    const FieldSym *mapped_by;   /* the other entity's field that has the column or table */
    unsigned cascade;            /* CASCADE_* */
    bool orphan_removal;
    Checks checks;
    JsonInfo json;
    const Annotation *embedded_ann, *json_type_ann;
    const Annotation **override_anns; /* @AttributeOverride, one or more */
    size_t override_count;
    bool embedded;               /* its columns are those of its class's fields */
    const char *join_table, *join_owner, *join_target; /* @ManyToMany without mappedBy: table and columns */
    TableIndex *join_indexes;    /* @JoinTable's uniqueConstraints */
    size_t join_index_count;
    /* Enums: a constant, its number and declaration. */
    bool enum_constant;
    unsigned ordinal;
    const EnumConstant *constant;
    MethodSym *constant_ctor; /* the constructor that creates it */
    bool component; /* a record's component */
    bool bound;     /* of a class that `binds`: its setting fills it */
};

typedef enum {
    LIB_NONE,
    LIB_LOGGER,       /* coil.Logger: annotation and logger class */
    LIB_GETTER,       /* coil.Getter annotation */
    LIB_SETTER,       /* coil.Setter annotation */
    LIB_ACCESS_LEVEL, /* coil.AccessLevel: argument of @Getter/@Setter */
    LIB_UTIL,         /* coil.util classes: List, Set, Map, ... */
    LIB_BUILTIN,      /* methods of a builtin type: "s".length(), Int.parseInt(s) */
    LIB_APPLICATION,  /* coil.boot.Application annotation */
    LIB_VALUE,        /* coil.boot.Value annotation */
    LIB_POST_CONSTRUCT, /* coil.boot.PostConstruct annotation */
    LIB_PRE_DESTROY,  /* coil.boot.PreDestroy annotation */
    LIB_SCHEDULED,    /* coil.boot.Scheduled annotation */
    LIB_ASYNC,        /* coil.boot.Async annotation */
    LIB_COMPONENT,    /* coil.boot.Component / Service / Repository */
    LIB_AUTOWIRED,    /* coil.boot.Autowired */
    LIB_BEAN,         /* coil.boot.Bean */
    LIB_PRIMARY,      /* coil.boot.Primary */
    LIB_QUALIFIER,    /* coil.boot.Qualifier */
    LIB_PROFILE,      /* coil.boot.Profile */
    LIB_CONFIG_PROPERTIES, /* coil.boot.ConfigurationProperties */
    LIB_IPC_SERVICE,       /* coil.ipc.IpcService */
    LIB_RETRYABLE,         /* coil.boot.Retryable */
    LIB_RECOVER,           /* coil.boot.Recover */
    LIB_TEST,         /* coil.test.Test / BeforeEach / AfterEach / BeforeAll / AfterAll (TestRole) */
    LIB_DISPLAY_NAME, /* coil.test.DisplayName */
    LIB_DISABLED,     /* coil.test.Disabled */
    LIB_BOOT_TEST,    /* coil.test.CoilBootTest */
    LIB_ACTIVE_PROFILES, /* coil.test.ActiveProfiles */
    LIB_MOCK_BEAN,    /* coil.test.MockBean */
    LIB_REST_CONTROLLER, /* coil.web.RestController */
    LIB_ROUTE,        /* coil.web.RouteMapping, coil.web.httpMethod.Get / Post / ... */
    LIB_CROSS_ORIGIN, /* coil.web.CrossOrigin */
    LIB_WEB_PARAM,    /* coil.web.PathVariable / RequestParam / RequestPart / RequestHeader / RequestBody */
    LIB_OVERRIDE,     /* coil.lang.Override (@Override) */
    LIB_ENTITY,       /* coil.data.Entity */
    LIB_TABLE,        /* coil.data.Table */
    LIB_ID,           /* coil.data.Id */
    LIB_GENERATED,    /* coil.data.GeneratedValue */
    LIB_GENERATION_TYPE, /* coil.data.GenerationType: argument of @GeneratedValue */
    LIB_COLUMN,       /* coil.data.Column */
    LIB_TRANSIENT,    /* coil.data.Transient */
    LIB_QUERY,        /* coil.data.Query */
    LIB_MODIFYING,    /* coil.data.Modifying */
    LIB_PARAM,        /* coil.data.Param */
    LIB_PAGEABLE_DEFAULT, /* coil.data.PageableDefault / SortDefault */
    LIB_TRANSACTIONAL, /* coil.data.Transactional */
    LIB_RELATION,     /* coil.data.ManyToOne / OneToOne / OneToMany / ManyToMany */
    LIB_JOIN_COLUMN,  /* coil.data.JoinColumn */
    LIB_JOIN_TABLE,   /* coil.data.JoinTable */
    LIB_UNIQUE_CONSTRAINT, /* coil.data.UniqueConstraint */
    LIB_INDEX,        /* coil.data.Index */
    LIB_EMBEDDED,     /* coil.data.Embedded */
    LIB_OVERRIDES,    /* coil.data.AttributeOverride / AttributeOverrides */
    LIB_JDBC_TYPE,    /* coil.data.JdbcTypeCode */
    LIB_ENTITY_CLASS, /* coil.data.Embeddable / MappedSuperclass / Inheritance / Discriminator... (EntityAnn) */
    LIB_JSON_IGNORE,  /* coil.json.JsonIgnore */
    LIB_JSON_PROPERTY, /* coil.json.JsonProperty */
    LIB_JSON_ALIAS,   /* coil.json.JsonAlias */
    LIB_ENABLE_WEB_SECURITY,    /* coil.security.EnableWebSecurity */
    LIB_ENABLE_METHOD_SECURITY, /* coil.security.EnableMethodSecurity */
    LIB_METHOD_SECURITY,        /* coil.security.PreAuthorize / PostAuthorize / Secured / RolesAllowed */
    LIB_AUTH_PRINCIPAL,         /* coil.security.AuthenticationPrincipal */
    LIB_ADVICE,            /* coil.web.RestControllerAdvice / ControllerAdvice */
    LIB_EXCEPTION_HANDLER, /* coil.web.ExceptionHandler */
    LIB_RESPONSE_STATUS,   /* coil.web.ResponseStatus */
    LIB_CONSTRAINT,        /* coil.validation.NotNull, Size, ... */
    LIB_VALID,             /* coil.validation.Valid / Validated */
} LibraryKind;

/* What a method of a test class is to `coil test`. */
typedef enum { TEST_NONE, TEST_CASE, TEST_BEFORE_EACH, TEST_AFTER_EACH, TEST_BEFORE_ALL, TEST_AFTER_ALL } TestRole;

/* Names a test class or method, and says if it is off. */
typedef struct {
    const Annotation *name_ann, *disabled_ann; /* @DisplayName, @Disabled */
    const char *name;                          /* folded; NULL: its own */
    const char *disabled;                      /* why; "" without a reason; NULL: it is on */
} TestInfo;

/* How a handler method's parameter gets its value. */
typedef enum {
    HP_REQUEST, /* coil.http.Request */
    HP_PATH,    /* @PathVariable */
    HP_PARAM,   /* @RequestParam, or a builtin-typed parameter without annotation */
    HP_HEADER,  /* @RequestHeader */
    HP_BODY,    /* @RequestBody */
    HP_RESPONSE,       /* coil.http.Response */
    HP_AUTHENTICATION, /* coil.security.Authentication or Principal: the user, null if anonymous */
    HP_PRINCIPAL,      /* @AuthenticationPrincipal: the authentication's principal */
    HP_CSRF,           /* coil.security.CsrfToken */
    HP_BINDING,        /* coil.validation.BindingResult, after a @Valid @RequestBody */
    HP_ERROR,          /* @ExceptionHandler methods: the exception */
    HP_PAGEABLE,       /* coil.data.Pageable: ?page=0&size=20&sort=name,desc */
    HP_SORT,           /* coil.data.Sort: ?sort=name,desc */
    HP_PART,           /* a part of a multipart body: @RequestPart, or a MultipartFile */
} HandlerParamKind;

/* What an HP_PART parameter gets. */
typedef enum {
    PART_VALUE, /* the part's content: a String, or read as JSON */
    PART_FILE,  /* coil.web.MultipartFile */
    PART_FILES, /* List<MultipartFile> */
} PartKind;

typedef struct {
    HandlerParamKind kind;
    PartKind part;
    const Annotation *ann;     /* NULL when implicit */
    const char *name;          /* path variable / parameter / header name */
    bool required;
    const char *default_value; /* NULL: none */
    int64_t page, page_size;   /* @PageableDefault's; page_size 0: the application's */
    const char **sort;
    size_t sort_count;
    bool sort_descending;
} HandlerParam;

typedef enum {
    MK_USER,         /* a declared method (decl set) */
    MK_CTOR,         /* a declared constructor (decl set) */
    MK_DEFAULT_CTOR, /* implicit no-argument constructor */
    MK_GETTER,       /* generated by @Getter (field set) */
    MK_SETTER,       /* generated by @Setter (field set) */
    MK_TO_STRING,    /* implicit toString(): "pkg.Class@<hex hashCode>" */
    MK_EQUALS,       /* implicit equals(C other): identity */
    MK_HASH_CODE,    /* implicit hashCode(): identity */
    MK_BRIDGE,       /* overrides `target`'s overridden method under another C++ name */
    MK_LAMBDA,       /* the body of a lambda (lambda set) */
    MK_ENUM_VALUES,  /* an enum's static values(): its constants in order */
    MK_ENUM_VALUE_OF, /* an enum's static valueOf(String) */
    MK_ENUM_NAME,    /* an enum's name() */
    MK_ENUM_ORDINAL, /* an enum's ordinal() */
    MK_ENUM_COMPARE, /* an enum's compareTo(E): by ordinal */
} MethodKind;

/* An instance field that can change, read or written where the lock of its
 * object may not be held: in a lambda, or in an inner class's method. `levels`:
 * how many objects out it is from the code's own. */
typedef struct {
    const FieldSym *field;
    unsigned levels;
} FieldUse;
typedef struct {
    FieldUse *items;
    size_t count;
} FieldUses;

/* A lambda or method reference, as sema lowered it. */
struct LambdaInfo {
    Type iface;             /* the functional interface it implements */
    MethodSym *method;      /* that interface's abstract method */
    Type *params;           /* its parameter types, substituted */
    size_t param_count;
    Type ret;               /* its return type, substituted (TY_VOID: none) */
    MethodSym *sym;         /* MK_LAMBDA: what `return` inside checks against */
    bool uses_this;         /* reads `this` (fields, methods): captures the object */
    FieldUses uses;         /* what it must lock for (it may run on another thread) */
    bool infer_ret;         /* checking it decides an open type parameter */
    Type inferred;          /* then: the type its body returns */
};

/* An @Retryable method's policy, folded. */
typedef struct {
    Type *retry_for; /* at least one: Exception if the annotation names none */
    size_t retry_count;
    Type *no_retry_for;
    size_t no_retry_count;
    int64_t attempts, delay, max_delay;
    double multiplier;
    MethodSym **recovers; /* its @Recover methods, subclasses before superclasses */
    Type *recover_types;  /* the exception each takes; TY_VOID: none, so any */
    size_t recover_count;
} RetrySpec;

struct MethodSym {
    StrView name;       /* constructors: the class name */
    MethodKind kind;
    Type ret;
    Type *params;
    size_t param_count;
    unsigned modifiers;
    bool variadic;      /* library only: any number of extra printable args */
    bool varargs;       /* last parameter is `T... xs`, of type List<T> */
    unsigned overload;  /* 0 if the name is unique in its class, else 1, 2, ...;
                           constructors are always numbered 1, 2, ... */
    const Member *decl; /* NULL for library and implicit/generated methods */
    ClassSym *owner;
    const char **tparams;   /* generic method: its type parameter names */
    unsigned tparam_count;
    Type **tbounds;         /* per type parameter: its bounds */
    unsigned *tbound_counts;
    Type *throws;           /* declared exceptions: `throws A, B` */
    size_t throws_count;
    bool is_abstract;       /* no body: abstract class or interface method */
    bool is_virtual;        /* C++ virtual: an instance method of a hierarchy class */
    bool is_default;        /* interface default method */
    MethodSym *overrides;   /* the first method it overrides, if any */
    bool cpp_override;      /* it has the C++ name of a method it overrides */
    const Annotation *override_ann; /* @Override */
    MethodSym *target;      /* MK_BRIDGE: the method it forwards to */
    LambdaInfo *lambda;     /* MK_LAMBDA */
    /* Constructors, per superclass: its super(...) call, if any, and that
     * call's target (or the implicit superclass constructor). `lead` counts
     * the this(...) / super(...) statements that start the body. */
    const Expr **super_calls;
    MethodSym **super_ctors;
    size_t lead;
    FieldSym *field;    /* MK_GETTER / MK_SETTER */
    /* Constructors: the this(...) call that starts the body, and its target. */
    const Expr *this_call;
    MethodSym *delegate;
    bool post_construct; /* @PostConstruct */
    bool pre_destroy;    /* @PreDestroy */
    const Annotation *scheduled_ann; /* @Scheduled */
    const Annotation *async_ann;     /* @Async */
    const Annotation *retry_ann;     /* @Retryable */
    const Annotation *recover_ann;   /* @Recover */
    RetrySpec *retry;                /* folded from retry_ann */
    FieldUses outer_uses;            /* fields of the objects around an inner class's */
    const char *schedule_kind;       /* a ::coil::boot::ScheduleText::Kind; NULL: none */
    const char *schedule, *schedule_initial; /* its texts; the delay may be NULL */
    /* Dependency injection: a bean's constructor and @Bean methods. */
    bool *shared_params;   /* per parameter (any constructor or @Bean method): the parameter is a shared bean */
    Wire *wires;           /* per parameter: what the container passes (the bean's constructor, @Bean methods) */
    const Annotation *bean_ann;    /* @Bean */
    const Annotation *primary_ann; /* @Primary on a @Bean method */
    const Annotation *autowired_ann; /* @Autowired on a constructor */
    const char *bean_name;         /* @Bean methods: the bean's name */
    const Annotation *profile_ann; /* @Profile on a @Bean method */
    const char *profile;           /* its expression, folded */
    /* Handler methods of a @RestController. */
    const Annotation **param_anns; /* per parameter: its coil.web annotation, or NULL */
    const Annotation *route_ann;   /* @Get, @RouteMapping, ... */
    const char *http_method;       /* "GET", ..., or NULL for @RouteMapping (every method) */
    const char *route_path;        /* the full path: class prefix + method path */
    const char *produces;          /* NULL unless given */
    const Annotation *cross_origin_ann; /* @CrossOrigin */
    struct CorsSpec *cors;         /* its arguments, folded */
    HandlerParam *hparams;         /* param_count entries */
    unsigned route_index;          /* 1, 2, ... within its class */
    /* Methods of a repository interface (coil.data). */
    const Annotation *query_ann, *modifying_ann;
    const char *sql;                /* @Query's, folded */
    const Annotation **query_params; /* per parameter: its @Param, or NULL */
    const char **param_names;       /* per parameter: the name :name refers to */
    const Annotation *transactional_ann; /* @Transactional, its own or its class's */
    /* Method security (coil.security): checked before the body runs. */
    const Annotation *security_ann;  /* @PreAuthorize, @Secured or @RolesAllowed, its own or its class's */
    const Annotation *post_security_ann; /* @PostAuthorize, its own or its class's */
    const char *pre_authorize;       /* @PreAuthorize's expression, folded */
    const char *post_authorize;      /* @PostAuthorize's: checked with the result */
    struct ExprPath *pre_paths, *post_paths; /* what they read of the method's values */
    size_t pre_path_count, post_path_count;
    const char **secured;            /* @Secured / @RolesAllowed: the authorities, any of which will do */
    size_t secured_count;
    JsonInfo json;
    StatusSpec status;              /* @ResponseStatus on a handler */
    const Annotation *handles_ann;  /* @ExceptionHandler */
    Checks checks;                  /* constraints on a getter: of its property */
    const char *checks_name;        /* that property's name */
    Checks *param_checks;           /* per parameter, or NULL */
    bool validated;                 /* a @Validated component's: they are checked on each call */
    TestRole test_role;             /* of a test class */
    TestInfo test;
};

/* "#order.owner" or "returnObject.owner" in a security expression: a
 * parameter or the result, then getters and fields. */
typedef struct {
    MethodSym *method; /* a method without parameters, or NULL */
    FieldSym *field;
} PathStep;
typedef struct ExprPath {
    const char *text; /* without the '#' */
    int param;        /* -1: the result */
    PathStep steps[8];
    size_t step_count;
} ExprPath;

/* An exception class that a class's @ExceptionHandler method handles. */
typedef struct {
    Type type;
    MethodSym *method;
} HandledError;

/* What a method's name can refer to: a property of the entity, or of one that
 * it refers to. */
typedef struct {
    StrView name;     /* "customerName" */
    const char *path; /* "customer.name" */
    Type type;
    bool is_entity;
    bool is_json;
} EntityProp;

/* A column of an entity, with those it inherits and those of @Embedded objects. */
typedef struct {
    FieldSym **path; /* the @Embedded fields it is in, then the field itself */
    size_t depth;
    const char *property; /* "address.city" */
    const char *name, *type; /* as FieldSym's column and column_type */
    int64_t length;
    bool nullable, unique;
    const char *table; /* which of a JOINED entity's tables has it */
} EntityColumn;

/* A method that the compiler implements for a repository: its query, and how
 * a ::coil::data::Store runs it. */
typedef struct {
    MethodSym *method;
    Type ret;          /* as seen from the repository */
    Type *params;
    const char *call;  /* the Store's method: "find_list", "native_one", ... */
    Type result;       /* native_*: what a row becomes (TY_VOID: not needed) */
    size_t arg_count;  /* the parameters that are values: a Sort or Pageable may follow */
    bool is_native;
    DerivedQuery derived; /* its properties are indices into props */
    const EntityProp *props;
    SqlPieces sql;
} RepositoryQuery;

struct ClassSym {
    StrView name;
    const char *qualified; /* "hello.Hello" */
    const char *package;   /* "hello" */
    LibraryKind library;   /* LIB_NONE for project classes */
    const char *cpp_name;  /* library classes: "::coil::Logger" */
    const char *display;   /* library classes: name in messages ("List", "Map.Entry") */
    const char *const *tparams; /* type parameter names of a generic library class */
    unsigned tparam_count;
    Type *supers;          /* library supertypes, in terms of tparams */
    size_t super_count;
    bool is_abstract;      /* abstract class or interface; Collection, Iterable: types only */
    bool is_interface;
    bool is_final;
    Type **tbounds;        /* project classes: per type parameter, its bounds */
    unsigned *tbound_counts;
    const Type *superclass; /* project classes: supers[0] when it is the superclass */
    size_t superclass_count; /* 0 or 1; exception classes may have more (supers[0..n)) */
    bool is_throwable;     /* coil.lang.Throwable or a subclass */
    bool prelude;          /* a coil.lang exception class (prelude.c) */
    bool used;             /* prelude: the program names it, or a class below it */
    bool in_hierarchy;     /* has supertypes or subtypes: a C++ class derived from Poly */
    bool has_subclasses;
    bool is_poly;          /* variables of this type hold subclass objects (heap) */
    bool is_functional;    /* interface with exactly one abstract method */
    MethodSym *sam;        /* that method */
    MethodSym **vis;       /* methods visible on the class: its own and inherited ones */
    size_t vis_count;
    int link_visit;
    int cycle_visit;
    bool user_equals;      /* declares equals(Object) */
    bool static_only;      /* Math, Objects, builtin types: no instances of the
                              class itself; its type parameters belong to its
                              static methods (Objects.equals(T, T)) */
    const ClassDecl *decl; /* NULL for library classes */
    FileScope *file;
    const SourceFile *src; /* file declaring the class (NULL for library) */
    bool is_public;
    FieldSym *logger; /* set when annotated @Logger */
    FieldSym **fields;
    size_t field_count;
    MethodSym **methods; /* declared, generated and implicit methods */
    size_t method_count;
    MethodSym **ctors; /* declared constructors, or the implicit one */
    size_t ctor_count;
    MethodSym *to_string; /* the zero-argument toString() (declared or implicit) */
    MethodSym *hash_code; /* the zero-argument hashCode() (declared or implicit) */
    int visit;            /* containment ordering state */
    bool is_application;  /* @Application: CoilApplication.run can start it */
    bool class_lit_used;  /* appears in `X.class` */
    const Annotation *ipc_ann; /* @IpcService on an @Application class */
    const char *ipc_service;   /* its name, folded */
    MethodSym *boot_ctor; /* beans: the constructor the container calls */
    /* Components (@Component, @Service, @Repository, @RestController). */
    bool is_component;
    bool is_controller;             /* @RestController */
    bool is_advice;                 /* @RestControllerAdvice, @ControllerAdvice */
    HandledError *handled;          /* its @ExceptionHandler methods: subclasses before their superclasses */
    size_t handled_count;
    StatusSpec status;              /* exception classes: @ResponseStatus */
    const Annotation *validated_ann; /* @Validated */
    const Annotation *component_ann;
    const char *bean_name;          /* beans: "userService" */
    const Annotation *prefix_ann;   /* @RouteMapping on the class */
    const Annotation *cross_origin_ann; /* @CrossOrigin on the class */
    struct CorsSpec *cors;          /* its arguments, folded */
    const char *route_prefix;       /* its folded path ("" if none) */
    ClassSym **beans;               /* @Application: its context's scanned classes, in registration order */
    size_t bean_count;
    BeanDef *bean_defs;             /* @Application: all its beans (classes, then @Bean methods) */
    size_t bean_def_count;
    bool web_security;              /* @Application: requests go through coil.security's filter chain */
    /* coil.security */
    const Annotation *enable_web_security_ann, *enable_method_security_ann;
    const Annotation *security_ann; /* @PreAuthorize, @Secured or @RolesAllowed on the class */
    const Annotation *post_security_ann; /* @PostAuthorize on the class */
    bool needs_data;            /* library: a class of coil/data/jdbc.hpp */
    bool needs_json;            /* library: a class of coil/json/mapper.hpp */
    bool needs_client;          /* library: a class of coil/web/client.hpp */
    bool needs_relay;          /* library: a class of coil/relay/relay.hpp */
    bool needs_tasks;           /* library: a class of coil/boot/tasks.hpp */
    bool needs_websocket;       /* library: a class of coil/web/websocket.hpp */
    bool websocket;             /* @Application: it has WebSocketConfigurer beans */
    bool needs_concurrent;      /* library: CompletableFuture (coil/util/concurrent.hpp) */
    bool has_async;             /* has @Async methods: holds the application's executor */
    bool takes_security_errors;     /* a library class whose lambdas get an AuthenticationException, ... */
    bool lib_extendable;            /* a library class a project class may extend (OncePerRequestFilter) */
    const Annotation *primary_ann;  /* @Primary */
    const Annotation *profile_ann;  /* @Profile */
    const char *profile;            /* its expression, folded */
    const Annotation *config_ann;   /* @ConfigurationProperties */
    const char *config_prefix;      /* its prefix, folded */
    bool binds;                     /* settings can fill its objects: coil_bind() */
    bool is_configuration;          /* @Configuration */
    /* Tests: classes of the project's test/ directory. */
    bool is_test;
    const Annotation *boot_test_ann, *active_profiles_ann; /* @CoilBootTest, @ActiveProfiles */
    TestInfo test;
    ClassSym *test_app;             /* @CoilBootTest: the application whose beans it gets */
    const char **test_settings;     /* key, value, key, value, ... */
    size_t test_setting_count;      /* pairs */
    const char **test_args;
    size_t test_arg_count;
    MethodSym **test_methods;       /* those with a role, superclasses' first; tests in order */
    size_t test_method_count;
    bool mocked;                    /* a test makes mocks of it: coil_mock_new() */
    bool mock_hooks;                /* mocked, or a superclass of one: its methods ask the mock */
    const Annotation *entity_ann;   /* @Entity */
    const Annotation *table_ann;    /* @Table */
    const char *table;              /* entities: the table's name (SINGLE_TABLE: the root's) */
    const Annotation *entity_anns[EA_COUNT]; /* @Embeddable, ... */
    EntityColumn *columns;
    size_t column_count;
    FieldSym **relations;           /* its relation fields, with inherited ones */
    size_t relation_count;
    TableIndex *indexes;            /* of the class's table: with JOINED, a subclass's @Table may add to it */
    size_t index_count;
    ClassSym *entity_parent, *entity_root; /* the entity it extends, and the topmost one (itself if none) */
    InheritanceKind inheritance;    /* the root's strategy; INHERIT_NONE without entity subclasses */
    const char *discriminator, *kind; /* the column that tells the class of a row, and its value */
    const char *entity_name;
    ClassSym **family;              /* itself and its entity subclasses, abstract ones too */
    size_t family_count;
    ClassSym **entities;            /* @Application: the entities in its packages */
    size_t entity_count;
    bool entity_visit;              /* ordering state */
    /* Interfaces that extend coil.data.CrudRepository<entity, id>. */
    bool is_repository;
    bool is_jpa;                    /* also JpaRepository */
    Type entity_type, id_type;
    RepositoryQuery *queries;
    size_t query_count;
    const Annotation *transactional_ann; /* @Transactional */
    bool transactional;             /* has such methods: holds the application's database */
    /* Threads (runtime/include/coil/lang/monitor.hpp). */
    bool guarded;                   /* shared by threads, with fields that change: every method locks it */
    bool has_monitor;               /* guarded, or has synchronized instance methods */
    bool has_class_monitor;         /* has static synchronized methods */
    /* Enums, records, nested and anonymous classes. */
    bool is_enum;
    bool is_record;
    FieldSym **constants;           /* an enum's constants, in order */
    size_t constant_count;
    ClassSym *outer;                /* a nested class: the class it is declared in */
    const char *flat;               /* nested: its C++ name, "Outer_coiln_Inner"; NULL: c->name */
    const char *binary;             /* nested: Java's binary name, "pkg.Outer$Inner" (toString, getName) */
    bool is_anon;                   /* an anonymous class (new X() { ... }) */
    bool is_inner;                  /* a nested class that is not static: its objects keep the outer one */
    bool has_inner;                 /* objects of inner or anonymous classes keep this class's objects */
    const Expr *anon_expr;          /* its new expression */
    bool anon_checked;              /* its bodies were checked where it is created */
    struct AnonCapture *captures;   /* locals it copies from the method that creates it */
    size_t capture_count;
    bool uses_outer;                /* its methods use the object that creates it: coil_outer */
    ClassSym *anon_scope;           /* the class whose method creates it */
    unsigned anon_count;            /* anonymous classes declared in it: Outer$1, Outer$2, ... */
};

/* A local of the enclosing method that an anonymous class copies into a
 * field, coil_cap_<name>. */
typedef struct AnonCapture {
    StrView name;
    unsigned local_id; /* a pattern variable's number, else 0 */
    Type type;
    Expr *value; /* the local, as the creating method reads it */
} AnonCapture;

typedef struct {
    const CompilationUnit *unit;
    const char *rel_path; /* relative to the project's src/, '/'-separated */
    bool is_test;         /* relative to its test/, instead */
} SemaInput;

typedef struct {
    ClassSym **classes; /* project classes, in source order */
    size_t class_count;
    ClassSym **def_order; /* the same classes, each after the classes its fields contain */
    ClassSym *entry;
    MethodSym *entry_main;
    MethodSym *entry_ctor; /* no-argument constructor, for an instance main */
    FieldSym **static_fields; /* in initialization order */
    size_t static_field_count;
    bool uses_boot; /* has an @Application class */
    bool multi_super; /* some exception class has several superclasses */
    const ClassSym *throwable; /* coil.lang.Throwable, when the program uses exceptions */
    ClassSym **exceptions;     /* all of coil.lang's; `classes` has only the used ones */
    size_t exception_count;
    bool uses_web;  /* has a @RestController: classes get JSON writers */
    bool uses_json; /* a column holds JSON: classes get JSON writers */
    bool uses_mapper; /* names a class of coil.json */
    bool uses_client;     /* names RestClient */
    bool uses_ipc;        /* has an @IpcService */
    bool uses_retry;      /* has an @Retryable method */
    bool uses_relay;     /* names a class of coil.relay */
    bool uses_websocket;  /* names a class of coil.web.socket */
    bool uses_tasks;      /* has @Async methods, or names TaskScheduler or CronTrigger */
    bool uses_concurrent; /* names CompletableFuture */
    bool mvc_configurer; /* a class implements coil.web.WebMvcConfigurer */
    bool uses_jdbc; /* names JdbcTemplate, RowMapper or ResultSet */
    bool uses_validation; /* has constraints: classes get coil_validate() */
    bool uses_binding; /* has @ConfigurationProperties classes */
    bool has_tests;        /* there are test files: main() runs the tests */
    bool uses_boot_tests;  /* has @CoilBootTest classes */
    bool uses_test_client; /* names RestTestClient */
    ClassSym **tests;      /* the test classes, by name */
    size_t test_count;
} Program;

/* Returns true if no errors were reported. `out` is valid only on success. */
bool sema_check(const SemaInput *files, size_t count, Arena *arena, Diag *diag, Program *out);

/* Can a setting fill this field? (FieldSym.bound: one does.) */
bool sema_binds_field(const FieldSym *f);

/* ---- For editors (ide.c) -------------------------------------------------- */

/* A .cl file as sema saw it: what its names can mean. */
typedef struct {
    const CompilationUnit *unit;
    const char *package;
    ClassSym **imports;
    size_t import_count;
    bool prelude;
} SemaFile;

typedef struct {
    StrView name; /* a view into the source: where it is declared */
    Type type;
} SemaLocal;

typedef enum {
    PROBE_NONE,
    PROBE_NAME,   /* a plain name in code */
    PROBE_MEMBER, /* `type`.name */
    PROBE_TYPE,   /* a type name */
    PROBE_CASE,   /* a case label of a switch on `type` */
} SemaProbeKind;

/* What was in scope where sema checked the probed name. */
typedef struct {
    SemaProbeKind kind;
    Type type;
    ClassSym *cls;
    bool is_static;
    const SemaLocal *locals; /* in order of declaration */
    size_t local_count;
} SemaProbe;

typedef struct {
    /* In: a place in a source's text. The name that covers it is described in
     * `hit`; then only the bodies of that file are checked, and nothing after. */
    const char *probe;
    const SourceFile *only;
    /* Out. */
    SemaProbe hit;
    Arena *arena;
    ClassSym **classes; /* all, with coil.lang's */
    size_t class_count;
    ClassSym **libs;
    size_t lib_count;
    SemaFile *files; /* those given, then coil.lang's */
    size_t file_count;
    ClassSym *builtins[TY_PARAM + 1];
    ClassSym *object_cls, *array_cls, *comparable_cls;
} SemaWorld;

/* sema_check for an editor: also checks partial trees, and lambdas that
 * nothing gives a type. `world` must be zero but for probe and only. */
bool sema_check_ide(const SemaInput *files, size_t count, Arena *arena, Diag *diag, Program *out, SemaWorld *world);
/* Makes `world` the one that the functions below work on. */
void sema_use(const SemaWorld *world);
/* t, from a member of `owner`, as seen through receiver type recv (which may
 * be TY_ERROR), with the type arguments of generic method m (or NULL). */
Type sema_type_in(Type t, const ClassSym *owner, Type recv, const MethodSym *m, const Type *margs);
/* Whether X.class works for c. */
bool sema_class_literal(const ClassSym *c);
bool sema_assignable(Type from, Type to);
/* Can code in class `from` use a member of `owner` with `mods`? */
bool sema_accessible(ClassSym *from, ClassSym *owner, unsigned mods);

/* "Int", "String", "coil.Logger", ... */
const char *type_name(Type t);
bool type_eq(Type a, Type b);
/* t, a type in a member of `owner`, as seen from class c (a subtype of
 * owner): owner's type parameters replaced by c's arguments for it. */
Type type_in_class(Type t, const ClassSym *owner, const ClassSym *c);

#endif
