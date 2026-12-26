module o;

import coil.boot.Component;
import coil.security.oauth2.ClientAuthenticationMethod;
import coil.security.oauth2.ClientRegistration;
import coil.security.oauth2.ClientRegistrationRepository;
import coil.security.oauth2.ClientRegistrations;

// The provider's port is only known once the application runs.
@Component
public class Clients implements ClientRegistrationRepository {
    @Override
    public ClientRegistration findByRegistrationId(String id) {
        String idp = App.base + "/idp";
        switch (id) {
            case "idp":
            case "nonce":
            case "audience":
            case "key":
                return ClientRegistrations.fromIssuerLocation(idp).registrationId(id).clientId(id + "-client")
                    .clientSecret("s3cret").scope("openid", "email").build();
            case "social":
                return ClientRegistration.withRegistrationId("social").clientId("social-client").clientSecret("s3cret")
                    .clientAuthenticationMethod(ClientAuthenticationMethod.CLIENT_SECRET_POST)
                    .authorizationUri(idp + "/authorize").tokenUri(idp + "/token").userInfoUri(idp + "/user")
                    .userNameAttributeName("id").scope("read").build();
            case "down":
                return ClientRegistrations.fromIssuerLocation(App.base + "/nowhere").registrationId(id).clientId("x").build();
            default:
                return null;
        }
    }
}
