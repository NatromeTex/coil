module o;

import coil.http.Request;
import coil.http.Response;
import coil.http.ResponseEntity;
import coil.security.Base64;
import coil.security.DigestUtils;
import coil.security.KeyPair;
import coil.security.KeyPairGenerator;
import coil.security.jwt.ImmutableJWKSet;
import coil.security.jwt.JWKSet;
import coil.security.jwt.JwsHeader;
import coil.security.jwt.JwtClaimsSet;
import coil.security.jwt.JwtEncoder;
import coil.security.jwt.JwtEncoderParameters;
import coil.security.jwt.NimbusJwtEncoder;
import coil.security.jwt.RSAKey;
import coil.security.jwt.SignatureAlgorithm;
import coil.util.Instant;
import coil.util.List;
import coil.util.Map;
import coil.web.RequestHeader;
import coil.web.RestController;
import coil.web.httpMethod.Get;
import coil.web.httpMethod.Post;

// An OpenID provider where ann has already logged in and agreed.
@RestController
public class Provider {
    static RSAKey key = make("first");
    static RSAKey other = make("first");
    Map<String, Map<String, String>> codes = new Map<String, Map<String, String>>();

    static RSAKey make(String id) {
        KeyPair pair = KeyPairGenerator.getInstance("RSA").generateKeyPair();
        return new RSAKey.Builder(pair.getPublic()).privateKey(pair.getPrivate()).keyID(id).build();
    }

    static String issuer() {
        return App.base + "/idp";
    }

    @Get("/idp/.well-known/openid-configuration")
    public Map<String, String> configuration() {
        return Map.of("issuer", issuer(), "authorization_endpoint", issuer() + "/authorize", "token_endpoint",
            issuer() + "/token", "jwks_uri", issuer() + "/keys", "userinfo_endpoint", issuer() + "/user");
    }

    @Get("/idp/keys")
    public String keys() {
        return new JWKSet(key.toPublicJWK()).toString();
    }

    @Get("/idp/authorize")
    public void authorize(Request request, Response response) {
        Map<String, String> asked = new Map<String, String>();
        for (String name : List.of("client_id", "redirect_uri", "state", "nonce", "code_challenge")) {
            if (request.getParameter(name) != null) asked.put(name, request.getParameter(name));
        }
        String code = "code-" + codes.size();
        codes.put(code, asked);
        response.sendRedirect(asked.get("redirect_uri") + "?code=" + code + "&state=" + asked.get("state"));
    }

    static String token(String client, String nonce, RSAKey by) {
        JwtEncoder encoder = new NimbusJwtEncoder(new ImmutableJWKSet(new JWKSet(by)));
        JwtClaimsSet claims = JwtClaimsSet.builder().issuer(issuer()).subject("ann-1").audience(List.of(client))
            .issuedAt(Instant.now()).expiresAt(Instant.now().plusSeconds(60)).claim("nonce", nonce)
            .claim("name", "Ann").build();
        return encoder.encode(JwtEncoderParameters.from(JwsHeader.with(SignatureAlgorithm.RS256).build(), claims)).getTokenValue();
    }

    // 32 octets in hex: three digits make two of Base64's.
    static String base64url(String hex) {
        String digits = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
        String padded = hex + "00";
        String out = "";
        for (Int i = 0; i < 66; i += 3) {
            Int bits = 0;
            for (Int k = i; k < i + 3; k++) bits = bits * 16 + "0123456789abcdef".indexOf(padded.substring(k, k + 1));
            out += digits.substring(bits / 64, bits / 64 + 1) + digits.substring(bits % 64, bits % 64 + 1);
        }
        return out.substring(0, 43);
    }

    @Post("/idp/token")
    public ResponseEntity<Map<String, Object>> token(Request form) {
        String basic = form.getHeader("Authorization");
        Map<String, String> asked = codes.remove(form.getParameter("code"));
        String client = form.getParameter("client_id");
        String secret = form.getParameter("client_secret");
        if (basic != null) {
            String pair = Base64.decode(basic.substring(6));
            client = pair.substring(0, pair.indexOf(":"));
            secret = pair.substring(pair.indexOf(":") + 1);
        }
        String challenge = base64url(DigestUtils.sha256Hex(form.getParameter("code_verifier")));
        if (asked == null || !asked.get("client_id").equals(client) || !secret.equals("s3cret")
            || !asked.get("code_challenge").equals(challenge) || !asked.get("redirect_uri").equals(form.getParameter("redirect_uri"))) {
            ResponseEntity<Map<String, Object>> refused = ResponseEntity.status(400);
            Map<String, Object> why = Map.of("error", "invalid_grant", "error_description", "not what was asked");
            return refused.body(why);
        }
        Map<String, Object> answer = new Map<String, Object>();
        answer.put("access_token", "access-" + client);
        answer.put("token_type", "Bearer");
        answer.put("expires_in", 60);
        if (asked.get("nonce") != null) {
            answer.put("id_token", token(client.equals("audience-client") ? "someone-else" : client,
                client.equals("nonce-client") ? "stale" : asked.get("nonce"), client.equals("key-client") ? other : key));
        }
        return ResponseEntity.ok(answer);
    }

    @Get("/idp/user")
    public ResponseEntity<Map<String, Object>> user(@RequestHeader("Authorization") String token) {
        if (!token.startsWith("Bearer access-")) {
            ResponseEntity<Map<String, Object>> refused = ResponseEntity.status(401);
            return refused.body(null);
        }
        Map<String, Object> user = Map.of("sub", "ann-1", "id", 42, "email", "ann@example.com");
        return ResponseEntity.ok(user);
    }

    // For the API: this application's own access token.
    @Get("/idp/api-token")
    public String apiToken() {
        return token("api", "", key);
    }
}
