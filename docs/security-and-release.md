# Security & Release Notes

- Keep plain-text `secrets.h` ignored by Git; store only `secrets.h.example` and (optionally) `secrets.h.enc` in the public repository.
- Decrypt with OpenSSL when flashing:
  `openssl enc -d -aes-256-cbc -pbkdf2 -in firmware/smart_irrigation_esp32/secrets.h.enc -out firmware/smart_irrigation_esp32/secrets.h`
- Initial suggested tag: `v1.0-final1` (winter baseline before ESP-NOW master valve and ADC Schottky protection).
