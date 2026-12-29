entry t.Main;

import coil.Logger;
import coil.boot.Application;
import coil.boot.ApplicationContext;
import coil.boot.CoilApplication;
import coil.relay.Call;
import coil.relay.FormBody;
import coil.relay.RelayClient;
import coil.relay.Request;
import coil.relay.RequestBody;
import coil.relay.Response;
import coil.util.Duration;

import t.inner.AuthService;

@Logger
@Application
public class Main {

    void main() {
        ApplicationContext inner = CoilApplication.run(AuthService.class);
        ApplicationContext app = CoilApplication.run(Main.class);
        String base = "http://127.0.0.1:" + app.getEnvironment().getProperty("local.server.port");

        RelayClient client = new RelayClient.Builder()
            .readTimeout(Duration.ofSeconds(5))
            .addInterceptor(new Tracing())
            .addInterceptor(chain -> {
                log.info("-> {} {}", chain.request().method(), chain.request().header("X-Trace"));
                Response response = chain.proceed(chain.request());
                log.info("<- {}", response.code());
                return response;
            })
            .build();

        try {
            Request get = new Request.Builder().url(base + "/hello/ada").build();
            try (Response response = client.newCall(get).execute()) {
                log.info("{} {} {}", response.code(), response.isSuccessful(), response.body().string());
                log.info("{}", response.header("content-type"));
            }

            RequestBody json = RequestBody.create("{\"a\":1}", "application/json");
            Request post = new Request.Builder().url(base + "/echo").post(json).build();
            log.info("{}", client.newCall(post).execute().body().string());

            RequestBody form = new FormBody.Builder().add("name", "a b&c").add("n", "1").build();
            Request posted = new Request.Builder().url(base + "/echo").post(form).build();
            log.info("{}", client.newCall(posted).execute().body().string());

            Request delete = new Request.Builder().url(base + "/thing").delete().build();
            log.info("{}", client.newCall(delete).execute().body().string());

            // A 404 is an answer, not an exception.
            Response missing = client.newCall(new Request.Builder().url(base + "/nope").build()).execute();
            log.info("{} {}", missing.code(), missing.isSuccessful());

            Request ping = new Request.Builder().url("ipc://ok-service/ping").build();
            log.info("{}", new RelayClient().newCall(ping).execute().body().string());

            Call once = client.newCall(get);
            once.execute();
            try {
                once.execute();
            } catch (IllegalStateException e) {
                log.info("{}", e.getMessage());
            }
        } catch (IOException e) {
            log.info("failed: {}", e.getMessage());
        }

        try {
            Request nobody = new Request.Builder().url("ipc://nobody/x").build();
            new RelayClient().newCall(nobody).execute();
        } catch (IOException e) {
            log.info("no answer");
        }
        try {
            new Request.Builder().url("ftp://x").build();
        } catch (IllegalArgumentException e) {
            log.info("{}", e.getMessage());
        }
        inner.close();
        app.close();
    }
}
