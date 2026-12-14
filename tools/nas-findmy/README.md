# Find My na NAS-u in Home Assistant

Ta paket uporablja neuradni OpenHaystack/macless-haystack protokol. ESP32-S3
oddaja javni ključ prek BLE; Appleove naprave v bližini oddajo šifrirano
lokacijo, NAS pa jo prek macless-haystack končne točke prenese in Home
Assistant jo dešifrira.

Zasebni ključ ostane v `data/accessory.json`. Nikoli ga ne naloži v ESP32, Git,
nastavitve reverse proxyja ali javno spletno mesto.

## 1. Ustvari ključ

Na NAS-u v tej mapi zaženi:

```bash
python3 -m venv .venv
.venv/bin/pip install -r requirements.txt
.venv/bin/python generate_accessory.py --name "ESP32 Jiggler"
```

Skript izpiše **javni ključ za ESP32** in ustvari:

- `data/advertisement-key.hex` — javni ključ za upravljalno stran ESP32
- `data/accessory.json` — zasebni ključ za Home Assistant

## 2. Nastavi ESP32

Na upravljalni strani ESP32 v razdelku **Find My beacon za Home Assistant**:

1. stanje nastavi na **Vklopljeno**;
2. prilepi 56 znakov iz `data/advertisement-key.hex`;
3. izberi shranjevanje in pusti napravo, da se znova zažene.

Na ESP32 je shranjen izključno javni ključ.

## 3. Zaženi NAS storitvi

Kopiraj `.env.example` v `.env` in vnesi LAN naslov NAS-a. Nato:

```bash
docker compose up -d anisette
docker compose run --rm -it macless-haystack
```

Ob prvem zagonu interaktivno vnesi Apple ID, geslo in 2FA kodo. Prednostno
uporabi ločen Apple ID brez drugih naprav ali občutljivih podatkov. Ko se
izpiše `serving at port 6176 over HTTP`, končaj z `Ctrl+C`.

Sledi:

```bash
docker compose up -d macless-haystack
docker compose ps
```

Končna točka je `http://LAN-IP-NAS-A:6176`. Ne objavi je neposredno na internet.
Pred uporabo konfiguriraj v endpointovi `data/config.ini` oba parametra
`endpoint_user` in `endpoint_pass` z naključnimi, različnimi poverilnicami ter
omeji dostop do vrat `6176` na IP Home Assistanta. Integraciji nato posreduj
ti poverilnici.

## 4. Poveži Home Assistant

1. Prenesi integracijo prek pinjenega skripta, ki preveri SHA-256:
   `./install-ha-integration.sh /pot/do/home-assistant/config`.
2. Ponovno zaženi Home Assistant. S skriptom je nameščen pregledan commit
   `2f6c18f993a419791c3786371290d69c60e5ae15`.
3. Odpri **Nastavitve > Naprave in storitve > Dodaj integracijo**.
4. Izberi način **Endpoint** in vnesi
   `http://LAN-IP-NAS-A:6176`.
5. Uporabniško ime in geslo pusti prazno, razen če si ga predhodno nastavila v
   končni točki.
6. Prilepi vsebino `data/accessory.json`.
7. Po prvem poročilu se pojavijo entitete, podobne
   `device_tracker.esp32_jiggler` ter pripadajoči senzorji.

Datoteka `home-assistant-card.yaml` je pripravljena za zgodovino in zemljevid;
po potrebi popravi imena entitet.

## Omejitve in varnost

- Lokacija se posodobi le, ko bližnja Apple naprava zazna beacon in ima
  omrežno povezavo; ni realnočasovni GPS sledilnik.
- Statični public key je sčasoma lažje korelirati. Za zasebno, dolgotrajno
  sledenje je potrebno vrtenje ključev in dodatna logika, ki je ne vklopi brez
  izrecne potrebe.
- Apple lahko protokol ali prijavo kadar koli spremeni.
- Uporabljaj samo za lastne naprave oziroma z vednostjo in soglasjem
  lastnika. Ne uporabljaj tega za skrito sledenje osebam.
