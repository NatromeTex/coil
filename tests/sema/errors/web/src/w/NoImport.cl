module w;

@RestController
class NoImport {
    @Get("/x") void x() {}
}
