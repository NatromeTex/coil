module t;

import coil.boot.Configuration;
import coil.web.CorsRegistry;
import coil.web.WebMvcConfigurer;

// Global mappings, for every handler under /api.
@Configuration
public class WebConfig implements WebMvcConfigurer {
    @Override
    public void addCorsMappings(CorsRegistry registry) {
        registry.addMapping("/api/**")
            .allowedOrigins("https://app.example.com")
            .allowedMethods("GET", "PUT")
            .allowedHeaders("Content-Type", "X-Token")
            .exposedHeaders("X-Total")
            .allowCredentials(true)
            .maxAge(600);
    }
}
