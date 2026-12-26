module q;

/* Made with OpenSSL 3.5: openssl genpkey, pkey, pkeyutl. */
public class OpenSsl {
    static final String TEXT = "Grüße from OpenSSL";
    static final String DSA_PUBLIC_PEM = "-----BEGIN PUBLIC KEY-----\n" +
        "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\n" +
        "-----END PUBLIC KEY-----\n";
    static final String DSA_SEED = "MDQCAQAwCwYJYIZIAWUDBAMRBCKAIEMTQYNuhafNN4JF1v9jKRvQxNu1SqqiRwpbHW/MWQT6";
    static final String SIGNATURE = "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" +
        "4fL9AAAAAAAAAAAAAAAAABIkNUM=";
    static final String KEM_SEED = "MFQCAQAwCwYJYIZIAWUDBAQBBEKAQPE07IlLMRt3MvcWX/+JKUWWUk8zhuX7d4DGK56Uuf7Jd063IboVDiCT5flgPERR5qFYwgh2" +
        "7NG/q5q606SQxb0=";
    static final String KEM_PRIVATE_ONLY = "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" +
        "0b+rmrrTpJDFvQ==";
    static final String KEM_PUBLIC = "MIIDMjALBglghkgBZQMEBAEDggMhAB0rVKYVIklVz/paZSf8eqHbJ6SAgSNENkrhRWwahgZUD9r6Z9FpGWg7I0Non+imVu1ob0HV" +
        "HOsWZYfYNm/bL5UQdYIZs0LXSpdzUheYpitxSGh8Iz5MRzd0i/u6oJm5BihmxaYBaFasDbosi040yhbRzroGYNjpSXMcudhLovFI" +
        "sip7GZlmvSX5de0VNgSHKoIrN5GkMT/acqPCKviQiY6Do3MztmQEqrWsTY1GMx1BY0DCTDUEvprxhoU6SMHzPIHRQ3gRF2hqBdmE" +
        "RPsSxpA6EWPYg9/xBTOCnU9YchAgQPk1E8HZaVY6kjLyeK6MtircD6KFAU/Iy4LMOgsEL1MouetTzE7EbNKhthBAd7a4lU7WEA7S" +
        "Or5Tx3Xbge1CQ3e1ye4FqxkImdpIPBP2gLZXUGKQM2sJNQuFcdfMwpbbithhx2jCxUR4TLyWmsXXfAy7lwp0nf0zFYcJvmajmxdg" +
        "LR7RkxDGMO1CrXPHPNeIJ7ssrI18xO9hk0bzEGUmPMEoETtnsoTaDdaDjNqjUpkyjI4KpbZqrnq2yo2XuoaQXHaKxSO2E8Yzxz1D" +
        "fZyATV+olQhBlcSiAajnzldzkLoAstaqMgdMUMRjeCTYdIGrwxSQe8bJHyX8fk1llgIhdQoAnka1a/DyrlnIy6uVZejytARDEHwj" +
        "SKh7b4Ohb8Hpsq8oNYyGEN03JxQpdzAhrfbUJfBTDcSGjor1BWXpg8rXWxs3ZUPjONGnVL9TYhMFhZqpA0AMW4qrgy/QOnEsPdA0" +
        "u06hMnBsPqxSIPBlxXcHo5vSe/waML/lpVMZN2WDXRfLi1rZyaC8a5KZWIdnxjSWmekgIfqXccsAggMwwGGAjAbYBUNZgaTFSR8k" +
        "pGeJGFJosVekrNR7ZHY1U1XUDWwAUfZbv7imm93gLm/Kx/gpH53FteR0wOdakoHsRby3z448tnK8Xb7GsuLnaiVhVs+Zxl9qEccQ" +
        "Hhx8SqzYlLC3gF1IPrphmDVQWDigK/PFN5kzSzNqZM+0ELexBX4sdnN2gBBZuu8eas/+LV95TsJJIE5BBly4wRSyr7g6GgfI";
    static final String ENCAPSULATION = "Bk5llc37CfOiG37GdIxlWuaTGGb4WMH99BGSDd66VZkeVBf9GhIoAiAsWRGv36y+Am6MR3R2f7My/sziHLMpJG6oXCqSaw68b2OQ" +
        "Et4ySGC3Of+wkZi0EZQ77O8SwgK3m+OM7Mt5s6Mij+ZGzkp72scSm7jgP6sm9JO4K0Xtd1rk096EzAMTl/Yi2gaV2kLmb4aXJ4M6" +
        "4eD/b4e7WT1GK3FQjaVHhRsVXf5q9xoss9YiEvFZxVjB/JbOS3U8M/ECp35u9R1OJcAG0Z4ERN5ZFbZNtveNoTxNV7iQKGZ/FTSF" +
        "4kNKnpV1KDaXlGcCwJ66LMt6U5+DtZ9+mBkxyYF0fw9c239G+OaYCPixz691Sal7+X4jC9CK94Ioh4nNupnZbFrgqP5kYp7Y0cxc" +
        "qQ8yfLjRv4T2LVZY+1FRFr+jL/ulD0VgOMmyMtIzI4lRhtTl8gjy+2xg5db48SoakAtKVIoBh7Mlcyfl6chKMXXBC6RbRQIX23Eg" +
        "WDHi6GWjomD/NgLWCrxCmCVi9LYHN2bVB2U9aEEPaHp4TTaDbq9cOVYdGp7E1+frYqOq2HP4q/TDyWUNGC0CRik1Bfc07wDf7LKG" +
        "0zwvRqO4l42YD9ls5hw1HOc/tKRU4QIGLPA+ds5PIyOgLZx2gEiJfgdTQK2uUwcYeo2fdVUaZePIynM6DsTzcM5UZg2R6Ts7U/fA" +
        "QoK4laNLW7F3WnronI1Sum1CYZG5LtwW7EN7Ux4X43JCSXwZarlCIowKmHkDoAc+AwpReWCBQCtfRnzUo96sG0u29X5bWrwIyLTe" +
        "1gJJECh8YwEaMiWxJBpV2gHAzuMu1Ao9NlYhpsSwAVLYZmdh0qM8/g3WMSjvk+MmK9AEoLLqiQD4EwBZJjDyY3GduCl44iQGsLoi" +
        "Rb8tH85CmwpZ2G0Cbm3Hn17buAsqiMrK6kxHw8cNRjXZgqB80quL6XCDDb8+cEvviZpObtvw/kAM546Vz5eeJcaPmCCcWdH1XItK" +
        "lxMuGNQPOrNqqw9w8MpZjYha";
    static final String SECRET = "hnkOwffDdbBACgy758nhaVO6PAT2UPx3LPn0lnSg7R4=";
}
