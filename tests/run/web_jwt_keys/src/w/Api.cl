module w;

import coil.boot.Autowired;
import coil.security.AuthenticationPrincipal;
import coil.security.jwt.Jwt;
import coil.security.jwt.JwtClaimsSet;
import coil.security.jwt.JwtDecoder;
import coil.security.jwt.JwtEncoder;
import coil.security.jwt.JwtEncoderParameters;
import coil.web.RestController;
import coil.web.httpMethod.Get;
import coil.web.httpMethod.Post;

@RestController
public class Api {
    @Autowired
    private JwtEncoder encoder;
    @Autowired
    private JwtDecoder decoder;

    @Get("/me")
    public String me(@AuthenticationPrincipal Jwt jwt) { return jwt.getSubject(); }

    /* Signatures are random, so the token itself can't be in the expected output. */
    @Post("/token")
    public String token() {
        String token = encoder.encode(JwtEncoderParameters.from(JwtClaimsSet.builder().subject("bob").build())).getTokenValue();
        return token.length() + " " + decoder.decode(token).getSubject();
    }
}
