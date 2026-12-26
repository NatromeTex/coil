module k;

/* Made with OpenSSL: openssl genpkey, pkey, pkcs8, dgst. */
public class OpenSsl {
    static final String TEXT = "Hello from OpenSSL";
    static final String RSA_PRIVATE_PEM = "-----BEGIN PRIVATE KEY-----\n" +
        "MIIEvQIBADANBgkqhkiG9w0BAQEFAASCBKcwggSjAgEAAoIBAQCwyUYdszwNLqPr\n" +
        "jHSaJSTt77hdij23RHWKgM/t/klYOV+MUT7DVRRy+esHGCL5hCPkNGBjGdSEzlIa\n" +
        "0hFnbwUwG3qsatRllWODL0lXp0sJuv7u0SaodNnuQaVVnHZPFtGzjr4nbLPbK6dp\n" +
        "hetq3gQUshs8PPjJ+s3i6XgvWNFW2UHXF0kLWJKCBPbbd0tpGHlhg78ljtN1Sjm4\n" +
        "w1OaRdTUZs+A8+PdQBVDT3nMZsANeiLHROHqMsOz8ZoqwmFL2izq0glxuCoVQEna\n" +
        "JyuwqKMqOw6+ack8x5cQ+/GWwrSUuBda0qPoW9jvmUiM163E8302rGT60DomEWX1\n" +
        "Kc7Pi67NAgMBAAECggEABIW5lfPqUtoBFnr61qChn7aUrEvnhUMqkJb3+roZDTk2\n" +
        "gQPpC50nD0PmZ8GNz306X9GZL5/PCHCwt//ssw0rgE4LptJ6yXh3WblBco0UhdSz\n" +
        "Rc+y4fdPReGHBbghbKeESMgbhC2rMi2dND1ZRtwUFaVyvek/YgdY8feP/AIVJNgR\n" +
        "+DuVyLZue22WSxDvkRYSNE7BbxsrrU82UPiqu26j4gSzwj5PBsa4YW9LYDzcqZfK\n" +
        "SzabQ3K3j5Bgk5R1n+nEOVyG9uv0xf3Il4Mw+O/IH3hAGldefjS6bmzlxsg93Oik\n" +
        "cFcT7jOUPdMCWKqlprZnei3OldCifB2HMBEHwsJBoQKBgQDwg/OlW7WHXO6oSbUt\n" +
        "A5EvHKBBboXCsbpLHiAvd5+JgDa5uxTDbDhj+pwwa7AKHAgMo5TnPDiNE4hKjPqr\n" +
        "/DOETgxgkYuSVcIJzEs/r7WMGw0oE64s73etCd7W9Cw+x3aTzfbyHLuXAt3oGMlL\n" +
        "T/ocGgm0JOtAouqkzAsDFgcjMQKBgQC8KviTYM+to1vT2i3T4EcJKVUjfa5RqgCH\n" +
        "Rm0hhjqX4hvPYxCi6PAADZQ9xIrmvMWNx1HYAjGkTEicqNhlxj0L2OWtPEOLT6Hk\n" +
        "iszOlvAG6UC/j9yx+Us8Yq7TEXHKTDlxr+ZrISLS7WF8wI82znKEX2XgTmqxefzK\n" +
        "17LJnnzGXQKBgQCoHYOD1Ou5F1NWXFcAhNrJlHfL5KYopbQy53bV1wazxOP7xPHJ\n" +
        "e26bK8Ra8BrXpipWM01UqDpbGgkNGyfoaVvVIfzyzylA+yKrWJpMhNQgf5QdrEv1\n" +
        "6ti7IggaNghrRV70B2aSa1UQRBe6MQEa3GdVlzmrKpcp0fazhFA6Mv6AMQKBgHFs\n" +
        "NYogwQ6ZebCpwxYECs2q7HcIOxterhLckMu0bX0//iN0Q4LvhjuB8+mHn3KWNz7O\n" +
        "9raOG/49PUexPz+ZzxJlG4zg1pYS2jM4t1uP//8qeqz9urpM2tz7XwY7bavTZozw\n" +
        "yqOoxaT/EdRw/eK7bqv8FRywJ//y2D4s5shBkFTBAoGAG4ptVyB3EKaJf65pRQqM\n" +
        "u/mN5vl4y7plrMbuP/eOlhOLcJD7J9IC4LehJlZ+64jmiu+Xk9LNNBM3Oa8YugcX\n" +
        "btGLRYzbdvO+K5t4Lh4WvtzQo49yiUpJ5Mqmd1Z5QTGxYah8fWFySOgnLXABSJAS\n" +
        "gGTUTBL3Zq4Sc5hLbEStgSM=\n" +
        "-----END PRIVATE KEY-----\n";
    static final String RSA_PRIVATE = "MIIEvQIBADANBgkqhkiG9w0BAQEFAASCBKcwggSjAgEAAoIBAQCwyUYdszwNLqPrjHSaJSTt77hdij23RHWKgM/t" +
        "/klYOV+MUT7DVRRy+esHGCL5hCPkNGBjGdSEzlIa0hFnbwUwG3qsatRllWODL0lXp0sJuv7u0SaodNnuQaVVnHZP" +
        "FtGzjr4nbLPbK6dphetq3gQUshs8PPjJ+s3i6XgvWNFW2UHXF0kLWJKCBPbbd0tpGHlhg78ljtN1Sjm4w1OaRdTU" +
        "Zs+A8+PdQBVDT3nMZsANeiLHROHqMsOz8ZoqwmFL2izq0glxuCoVQEnaJyuwqKMqOw6+ack8x5cQ+/GWwrSUuBda" +
        "0qPoW9jvmUiM163E8302rGT60DomEWX1Kc7Pi67NAgMBAAECggEABIW5lfPqUtoBFnr61qChn7aUrEvnhUMqkJb3" +
        "+roZDTk2gQPpC50nD0PmZ8GNz306X9GZL5/PCHCwt//ssw0rgE4LptJ6yXh3WblBco0UhdSzRc+y4fdPReGHBbgh" +
        "bKeESMgbhC2rMi2dND1ZRtwUFaVyvek/YgdY8feP/AIVJNgR+DuVyLZue22WSxDvkRYSNE7BbxsrrU82UPiqu26j" +
        "4gSzwj5PBsa4YW9LYDzcqZfKSzabQ3K3j5Bgk5R1n+nEOVyG9uv0xf3Il4Mw+O/IH3hAGldefjS6bmzlxsg93Oik" +
        "cFcT7jOUPdMCWKqlprZnei3OldCifB2HMBEHwsJBoQKBgQDwg/OlW7WHXO6oSbUtA5EvHKBBboXCsbpLHiAvd5+J" +
        "gDa5uxTDbDhj+pwwa7AKHAgMo5TnPDiNE4hKjPqr/DOETgxgkYuSVcIJzEs/r7WMGw0oE64s73etCd7W9Cw+x3aT" +
        "zfbyHLuXAt3oGMlLT/ocGgm0JOtAouqkzAsDFgcjMQKBgQC8KviTYM+to1vT2i3T4EcJKVUjfa5RqgCHRm0hhjqX" +
        "4hvPYxCi6PAADZQ9xIrmvMWNx1HYAjGkTEicqNhlxj0L2OWtPEOLT6HkiszOlvAG6UC/j9yx+Us8Yq7TEXHKTDlx" +
        "r+ZrISLS7WF8wI82znKEX2XgTmqxefzK17LJnnzGXQKBgQCoHYOD1Ou5F1NWXFcAhNrJlHfL5KYopbQy53bV1waz" +
        "xOP7xPHJe26bK8Ra8BrXpipWM01UqDpbGgkNGyfoaVvVIfzyzylA+yKrWJpMhNQgf5QdrEv16ti7IggaNghrRV70" +
        "B2aSa1UQRBe6MQEa3GdVlzmrKpcp0fazhFA6Mv6AMQKBgHFsNYogwQ6ZebCpwxYECs2q7HcIOxterhLckMu0bX0/" +
        "/iN0Q4LvhjuB8+mHn3KWNz7O9raOG/49PUexPz+ZzxJlG4zg1pYS2jM4t1uP//8qeqz9urpM2tz7XwY7bavTZozw" +
        "yqOoxaT/EdRw/eK7bqv8FRywJ//y2D4s5shBkFTBAoGAG4ptVyB3EKaJf65pRQqMu/mN5vl4y7plrMbuP/eOlhOL" +
        "cJD7J9IC4LehJlZ+64jmiu+Xk9LNNBM3Oa8YugcXbtGLRYzbdvO+K5t4Lh4WvtzQo49yiUpJ5Mqmd1Z5QTGxYah8" +
        "fWFySOgnLXABSJASgGTUTBL3Zq4Sc5hLbEStgSM=";
    static final String RSA_PUBLIC = "MIIBIjANBgkqhkiG9w0BAQEFAAOCAQ8AMIIBCgKCAQEAsMlGHbM8DS6j64x0miUk7e+4XYo9t0R1ioDP7f5JWDlf" +
        "jFE+w1UUcvnrBxgi+YQj5DRgYxnUhM5SGtIRZ28FMBt6rGrUZZVjgy9JV6dLCbr+7tEmqHTZ7kGlVZx2TxbRs46+" +
        "J2yz2yunaYXrat4EFLIbPDz4yfrN4ul4L1jRVtlB1xdJC1iSggT223dLaRh5YYO/JY7TdUo5uMNTmkXU1GbPgPPj" +
        "3UAVQ095zGbADXoix0Th6jLDs/GaKsJhS9os6tIJcbgqFUBJ2icrsKijKjsOvmnJPMeXEPvxlsK0lLgXWtKj6FvY" +
        "75lIjNetxPN9Nqxk+tA6JhFl9SnOz4uuzQIDAQAB";
    static final String RSA_SHA256 = "Tz1k8vmsvZ0zX0AHQNq+eRGyVnMIls6bE0CRPVyrAFVFVkWkLjLqMjPtLcs56ACx9v67WgTgJTeGFgzUes2/wicR" +
        "aQFPtrug4b1Z8Bc/RLfeeA4gJMGVAcH+p3bndgFEOsRtHgoR4ITx3j7xFhH1F41BTfdXoRoWXgSvKiOmx7WS7ngP" +
        "CMy3KunSrtOZg42m+BwTz/vShZ5lOH4gESFZR6xMqS1NM2iZM4LZqIWWtbsshWP7OjYO/LDjQhrYEI1/WraoWDLQ" +
        "YaVXvU2iUcSkWVxWmXLmRLSMr/9E7bPXvh8kUdt42vzFplMfz7yrcDHUZ/HchZFYEbq9Dx2FBYchHw==";
    static final String RSA_SHA512 = "OejFwlF860L1F5jRrEXAL3OtSOHxQfgiNI+YhYhBn7eIXp3YHJQBi5ghOKBT+q/kUVg2Uj3D8VCoIjr0SBs/mcMj" +
        "J4swN/EOrD5vZO1nCvezr9ZGFHqVxH3XnWJiVxyrQ+We9jElljgO1FAQdQonoF4PJu4Qy/xbDBs/GgQlpFlBct0y" +
        "FjI8AW+Cf1SlnqucnBZ+RuGEBs26zZi+EuHQW+AYjFi7wGWEojxceSTkKra0s6SSpDmvZTuIBfyN0EpqK4agEBrm" +
        "Y45Hfjd5iMQm9MgqhXSfOs7Zxqeo8eeax6apo2aRn61RitO2bZuXbAwV1PA/qtkC2Nfns5u/9uALww==";
    static final String EC256_PRIVATE = "MIGHAgEAMBMGByqGSM49AgEGCCqGSM49AwEHBG0wawIBAQQgr98qKBS/hIxZDwGywyOJlgErHO3y3O74wxP2+0QL" +
        "1W+hRANCAAT/T0A/2z59e3VQeUxwz5Q42y/IcHo21s/sqk7DqGer9yaJAgOOH8IlNOLgQUArNFFZpnJziqfz7xkC" +
        "Vqht45SA";
    static final String EC256_PUBLIC = "MFkwEwYHKoZIzj0CAQYIKoZIzj0DAQcDQgAE/09AP9s+fXt1UHlMcM+UONsvyHB6NtbP7KpOw6hnq/cmiQIDjh/C" +
        "JTTi4EFAKzRRWaZyc4qn8+8ZAlaobeOUgA==";
    static final String EC256_SIGNATURE = "MEUCIQDJrY9tLvPC1Xgak6MWBeWDHSeKB971IeL8ifiaNRWGMAIgOKJe8nMN+lj4WtiBbQMnNf2kVsI31zYLIRN/" +
        "kqadbvE=";
    static final String EC384_PRIVATE = "MIG2AgEAMBAGByqGSM49AgEGBSuBBAAiBIGeMIGbAgEBBDAAfvEk4C9YtGX8Wbw8BcMf9FD7v80rNmyhS5RUwxIw" +
        "5wNdURE6D/yYoK7XEjGMlFahZANiAAQosSuB+xefgHRaasq6OS4iZkOQex6kTy4QJfuGWEp/Fgh52+RGv0esMK0C" +
        "CociTkeGwRueX9KNyJ8QFU8Cs+qAee7Ek2exvvhtWnpZQFV9pdGftRq/sR3unAxPxXZZKEo=";
    static final String EC384_PUBLIC = "MHYwEAYHKoZIzj0CAQYFK4EEACIDYgAEKLErgfsXn4B0WmrKujkuImZDkHsepE8uECX7hlhKfxYIedvkRr9HrDCt" +
        "AgqHIk5HhsEbnl/SjcifEBVPArPqgHnuxJNnsb74bVp6WUBVfaXRn7Uav7Ed7pwMT8V2WShK";
    static final String EC384_SIGNATURE = "MGUCMQDGW1xltr4eo70cEG3Sx5uDu8LbpmisLAiA42Uqk1bZP05FclI4PD7uFvRNDclYzAkCMFizMhFQhbti/oxd" +
        "pJqJgMgrjlrbP5GZNrjKoxDxj5u7Q++RW4RNpzy39rAEE6ZQ5w==";
    static final String EC521_PRIVATE = "MIHuAgEAMBAGByqGSM49AgEGBSuBBAAjBIHWMIHTAgEBBEIBUzuL2N5nZ9Wq70+ZbtoRP0pGjngk6ZBpLeX/Vp/p" +
        "vt2HOhnndQ+oRGknenibgRPclNr1PJ+fV0VDjd1eiMcyxGahgYkDgYYABAAbrBcFEqGEUis9PQ6zcWc7Ega431nx" +
        "8AjckZY0xkSldyyAggTBpdr4jf4KXRlsUQXu9nJw+WOXU31AX8PBIDqoeAHHeg/KOibix4sRkHwW08laiDdzdD+T" +
        "ZBkF/YY2eP/RDxb8+vjhA6eq+QGZsqfn1pV2OkR4KPFI7CiMen8TJBO6pQ==";
    static final String EC521_PUBLIC = "MIGbMBAGByqGSM49AgEGBSuBBAAjA4GGAAQAG6wXBRKhhFIrPT0Os3FnOxIGuN9Z8fAI3JGWNMZEpXcsgIIEwaXa" +
        "+I3+Cl0ZbFEF7vZycPljl1N9QF/DwSA6qHgBx3oPyjom4seLEZB8FtPJWog3c3Q/k2QZBf2GNnj/0Q8W/Pr44QOn" +
        "qvkBmbKn59aVdjpEeCjxSOwojHp/EyQTuqU=";
    static final String EC521_SIGNATURE = "MIGIAkIA9/up8huVx1dtD3ziPUCY3pfZ5ftoU/eleLhXiJcZf350P8zsqjXuLyxruDpslOylsyatZ8mglRFyyO60" +
        "zjK0VXgCQgDtwx6gznPQAooZGia5IqhWpaljaIx65bHtXHmsVGxn+GCFqvKSMz/QYerhbaVrIKqHqeyd1ms/VLbq" +
        "qnT9yZNo3Q==";
    static final String SMALL_PUBLIC = "MIGfMA0GCSqGSIb3DQEBAQUAA4GNADCBiQKBgQC4MaftWi2qQ2a7SpAC1F4Lu6jPG9S3Sa3YFFGTaGVhxUHjZBpR" +
        "fgKRf34xn/x9bN8PGjRh6887zWkarjOI1H2zkL2sWIuZ/lOV1i/0GqK7MPVG524pnMosmrRZZuNxmEVi6qksjOSO" +
        "UQCJUwadyeqL5izTWX8Dq2ihVgA20X45lwIDAQAB";
    static final String K1_PUBLIC = "MFYwEAYHKoZIzj0CAQYFK4EEAAoDQgAEfkc4AqrQ4agCATG4GITTaabqm6Arfo+9QIrT/IOW0L0BE09CBMsWTohh" +
        "nlnfcDQ5Zf/7vV7n7Ehk2byTT9y/9A==";
    static final String RS256 = "eyJhbGciOiAiUlMyNTYifQ.eyJzdWIiOiAiYW5uIiwgImV4cCI6IDQxMDI0NDQ4MDB9.jIsk92lBwk1saSGWF8iC" +
        "ipCWH_2zFMLXnpMcjeJcuGg7qTz2xLX0ZV2EvUM0v_E9bbEN9B1R6jl6d8uZIBA6ao6t9wP9oaaB_AaVbXl2Zjco" +
        "_w9wpA1xver_cGnFpL5TJSGWhT-cKAdsY9vloGrj10kibUaFnktHIOb092QD2k7ddgmIdt2Dnx8p3Hoi2RCkjKzC" +
        "SqtWSfJUsT9cYLKwV0RJHoOg2rpsPS1HFsgG5O1rbwKbfgXiPaFKQ2HNE8d5udISdNlaMF8px31LbP5pgkb3RYLL" +
        "xJ38a5sT-7sfsnWMa4s7F8L3IY2JcAgWRHIGFqtFcHbxlNEtyAAPEw1rOg";
    static final String PS384 = "eyJhbGciOiAiUFMzODQifQ.eyJzdWIiOiAiYW5uIiwgImV4cCI6IDQxMDI0NDQ4MDB9.k8E7CHy_k35fWD5ZrkEv" +
        "3-GHGU0LHJZTgHfJ32GZE_ewBleRi8E0ZeEU0C3VIRKDN6vO-HHZ4Y3MPvZoJ46VzM1cbQuQvuBT9Qg7uikOAQai" +
        "Hxb_ieb8XPwlzDh5tQWJ6GxRlURZbuHUjvtIVOQJ0odBjXKJiBkJhcIJTpxgZECRE2vBVQOeda6UeBt5XZ8F2gGK" +
        "lMkvUM1HdocukHH1GqPx6i51uGWUR1102wFJVEyGoUnXy1HhjV1oXy7FnidZ9eWlGpOfFo5ZqcbY-YPJC3Va9gv2" +
        "8vENzUVyHr3mVwX3pcvr_NPYj0J0g8b_cEOgqrHlFKeP6MnqAqA7Q4OPDg";
    static final String ES256 = "eyJhbGciOiAiRVMyNTYifQ.eyJzdWIiOiAiYW5uIiwgImV4cCI6IDQxMDI0NDQ4MDB9.EndGmUx6cbk1agssLAwV" +
        "wLmHkuLWl7qGvHfsqFxy6U9dI4Ub3z_RVdJLv_orTAKH5Ltfl1Txlr9-KWs2zsokMw";
    static final String ES512 = "eyJhbGciOiAiRVM1MTIifQ.eyJzdWIiOiAiYW5uIiwgImV4cCI6IDQxMDI0NDQ4MDB9.AV8YQhLuG2QD-Nb2gIkX" +
        "En6K-O1g9W3vA2HmsU9R8VzSl66GQWc7mzYcWz3-Sy63e41IvAymbDdbmVYzVL9zS5ZNAQfmbxpgjxFLOnNra4dn" +
        "5GA7jGs3tDEWYVgekwdnM9u2qxmDi_BbCV1XQQ5fD-kmCvioIfAqDdjVdtUT7suqCVyF";
    static final String NONE = "eyJhbGciOiAibm9uZSJ9.eyJzdWIiOiAiYW5uIiwgImV4cCI6IDQxMDI0NDQ4MDB9.";
}
