module t;

import coil.boot.Configuration;
import coil.boot.Value;
import coil.web.ResourceHandlerRegistry;
import coil.web.WebMvcConfigurer;

@Configuration
public class WebConfig implements WebMvcConfigurer {
    @Value("${env.STATIC_LOCATION}")
    private String location;

    @Override
    public void addResourceHandlers(ResourceHandlerRegistry registry) {
        registry.addResourceHandler("/**").addResourceLocations(location);
    }
}
