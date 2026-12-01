# MoonX360 v0.2.7 corrigida

## O que mudou

- **Novo PIN funciona após expirar.** Se o PC ainda estiver esperando o código anterior, o MoonX360 abre uma nova tentativa de pareamento. Confirmei no Xbox 360 que um PIN diferente apareceu.
- **Central de Computadores na primeira abertura.** Sem pareamento salvo, a busca começa automaticamente e os PCs encontrados aparecem no carrossel. Use **Parear novo PC** se precisar informar o IP.
- **Visual renovado.** Novo splash, tema Aurora, fundos animados como Contornos e Biblioteca em grade.
- **Mais opções para jogar.** Resolução personalizada, perfil CRT na lista principal, oito idiomas e entrada de texto pelo celular via QR.

## Como configurar o Sunshine para reduzir o atraso

1. **No PC**, abra `https://localhost:47990` e entre em **Configuration → Advanced**.
2. Em **MPEG-2 Support**, selecione a última opção, **Sunshine will advertise support for MPEG-2/H.262 video**. Ela corresponde a `mpeg2_mode = 2`. Salve e aplique. Se esse campo não existir na sua versão, use H.264.
3. **No Xbox**, encerre a transmissão. No MoonX360, abra **Ajustes de transmissão → Vídeo → Decodificação → Codec de vídeo**. Selecione **MPEG-2** e inicie outra sessão.
4. **Compare na mesma cena.** Use cabo de rede quando possível e comece com **720p, 60 FPS e 10 Mbps**. Se houver perda de pacotes, reduza o bitrate. Se o PC ficar sobrecarregado ao codificar MPEG-2, volte para H.264.

Deixe o codificador do Sunshine em **Automático** no primeiro teste. A opção MPEG-2 libera o formato para o Xbox solicitar. O atraso depende da codificação no PC, da rede e da decodificação no Xbox. [Configuração oficial do Sunshine](https://github.com/LizardByte/Sunshine/blob/master/docs/configuration.md#mpeg2_mode)

## Instalar ou atualizar

Baixe **MoonX360-v0.2.7.zip** e abra **default.xex**. Se já tiver a v0.2.7, feche o MoonX360, substitua **default.xex** pelo desta publicação e mantenha a pasta **moonlight/** para preservar seus PCs, pareamentos e preferências.

[README e galeria](https://github.com/fransley2/MoonX360#readme)