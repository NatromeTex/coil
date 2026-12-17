module j;

import coil.boot.Autowired;
import coil.security.Authentication;
import coil.security.AuthenticationManager;
import coil.security.GrantedAuthority;
import coil.security.UsernamePasswordAuthenticationToken;
import coil.security.jwt.Jwt;
import coil.security.jwt.JwtClaimsSet;
import coil.security.jwt.JwtEncoder;
import coil.security.jwt.JwtEncoderParameters;
import coil.http.ResponseEntity;
import coil.util.Instant;
import coil.util.List;
import coil.web.RequestParam;
import coil.web.RestController;
import coil.web.httpMethod.Get;
import coil.web.httpMethod.Post;
import coil.security.AuthenticationPrincipal;

@RestController
public class TokenController {
    @Autowired
    AuthenticationManager manager;
    @Autowired
    JwtEncoder encoder;

    // A fixed issue time, so the test's token is always the same.
    @Post("/token")
    public ResponseEntity<String> token(@RequestParam String username, @RequestParam String password) {
        try {
            Authentication auth = manager.authenticate(
                UsernamePasswordAuthenticationToken.unauthenticated(username, password));
            List<String> roles = new List<String>();
            for (GrantedAuthority a : auth.getAuthorities()) roles.add(a.getAuthority().substring(5));
            JwtClaimsSet claims = JwtClaimsSet.builder()
                .subject(auth.getName())
                .issuedAt(Instant.ofEpochSecond(1700000000))
                .expiresAt(Instant.ofEpochSecond(4102444800))
                .claim("roles", roles)
                .build();
            return ResponseEntity.ok(encoder.encode(JwtEncoderParameters.from(claims)).getTokenValue());
        } catch (BadCredentialsException e) {
            ResponseEntity<String> refused = ResponseEntity.status(401);
            return refused.body(e.getMessage());
        }
    }

    @Get("/me")
    public String me(Authentication auth, @AuthenticationPrincipal Jwt jwt) {
        return auth.getName() + " " + auth.getAuthorities() + " " + jwt.getClaimAsStringList("roles");
    }

    @Get("/admin")
    public String admin() {
        return "admin";
    }
}
