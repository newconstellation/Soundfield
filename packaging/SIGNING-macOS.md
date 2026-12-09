# Signing and notarizing the Mac release

CI signs SF2.app, SF2.vst3 and SF2.component with a Developer ID certificate and has Apple notarize
them once five repository secrets exist. Until then, builds are signed ad hoc and need the
`xattr` step in INSTALL.txt. Everything below is done once, on a Mac with a web browser. No
Homebrew or Xcode needed.

## 1. Apple Developer Program

Enroll at <https://developer.apple.com/programs/enroll/> (US$99 a year). Approval can take a day or two.

## 2. Developer ID Application certificate

1. Open **Keychain Access** (Applications > Utilities). Menu **Keychain Access > Certificate
   Assistant > Request a Certificate From a Certificate Authority...** Enter your email and name,
   choose **Saved to disk**, and save the `.certSigningRequest` file.
2. Go to <https://developer.apple.com/account/resources/certificates/add>, pick
   **Developer ID Application**, upload that file, and download the `.cer`.
3. Double-click the `.cer` to add it to Keychain Access.
4. In Keychain Access, under **My Certificates**, right-click
   **Developer ID Application: <your name> (<team id>)** > **Export...** Save as
   `SF2-signing.p12` on the Desktop and choose a password.
5. In Terminal, copy the file as text: `base64 -i ~/Desktop/SF2-signing.p12 | pbcopy`

## 3. Notarization password and Team ID

1. At <https://account.apple.com>, **Sign-In and Security > App-Specific Passwords**, create one
   named "SF2 notarization" and copy it.
2. Your Team ID (10 characters) is on <https://developer.apple.com/account> under **Membership details**.

## 4. GitHub secrets

At <https://github.com/newconstellation/Soundfield/settings/secrets/actions>, add these with
**New repository secret**:

| Name | Value |
| --- | --- |
| `MACOS_CERT_P12` | paste from step 2.5 |
| `MACOS_CERT_PASSWORD` | the .p12 password from step 2.4 |
| `APPLE_ID` | your Apple Account email |
| `APPLE_APP_PASSWORD` | the app-specific password from step 3.1 |
| `APPLE_TEAM_ID` | the Team ID from step 3.2 |

## 5. Publish a signed release

At <https://github.com/newconstellation/Soundfield/actions/workflows/ci.yml>, **Run workflow** on
`main`. It rebuilds, signs, notarizes and replaces the zip on the current release. Every later
merge to `main` is signed automatically.

The Developer ID certificate lasts five years. Delete `SF2-signing.p12` from the Desktop once the secret is saved.
