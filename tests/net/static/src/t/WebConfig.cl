module t;

import coil.boot.Configuration;
import coil.web.CorsRegistry;
import coil.web.ResourceHandlerRegistry;
import coil.web.WebMvcConfigurer;

@Configuration
public class WebConfig implements WebMvcConfigurer {
    @Override
    public void addResourceHandlers(ResourceHandlerRegistry registry) {
        registry.addResourceHandler("/media/**")
            .addResourceLocations("file:media/", "fallback")
            .setCachePeriod(3600);
        registry.addResourceHandler("/docs/**", "/papers/**").addResourceLocations("file:./media/sub").setCachePeriod(0);
    }

    @Override
    public void addCorsMappings(CorsRegistry registry) {
        registry.addMapping("/media/**").allowedOrigins("https://app.example");
    }
}
