module t;

import coil.web.MultipartFile;
import coil.web.RequestParam;
import coil.web.RestController;
import coil.web.httpMethod.Post;

@RestController
public class UploadController {
    @Post("/open")
    public String open(@RequestParam(required = false) MultipartFile file) {
        return "open " + (file == null ? "nothing" : file.getSize() + " bytes");
    }

    @Post("/private")
    public String secret(@RequestParam MultipartFile file) {
        return "private " + file.getSize() + " bytes";
    }
}
