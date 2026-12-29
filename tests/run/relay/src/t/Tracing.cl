module t;

import coil.relay.Interceptor;
import coil.relay.Request;
import coil.relay.Response;

public class Tracing implements Interceptor {
    @Override
    public Response intercept(Interceptor.Chain chain) throws IOException {
        Request request = chain.request().newBuilder().header("X-Trace", "traced").build();
        return chain.proceed(request);
    }
}
