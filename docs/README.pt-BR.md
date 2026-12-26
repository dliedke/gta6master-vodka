# GTA VI Trainer

[English](../README.md) | [简体中文](README.zh-CN.md) | [Deutsch](README.de.md) | [Français](README.fr.md) | [Español](README.es.md) | [Italiano](README.it.md) | **Português (Brasil)** | [Nederlands](README.nl.md) | [日本語](README.ja.md) | [العربية](README.ar.md)

Um trainer para o modo single-player de GTA VI no Windows x64. É um fork do [oakboat/gta6master](https://github.com/oakboat/gta6master) com melhorias.

<p align="center">
  <a href="https://www.buymeacoffee.com/dliedke" target="_blank" rel="noopener noreferrer"><img src="https://cdn.buymeacoffee.com/buttons/v2/default-yellow.png" alt="Buy Me a Coffee" height="45"></a>
</p>

<p align="center">☕ Se o trainer deixou seu jogo mais divertido, que tal me pagar um café? Isso ajuda a manter as atualizações chegando. Muito obrigado pelo apoio! ❤️</p>

<table align="center">
  <tr>
    <td align="center" width="50%"><img src="images/menu-favorites.png" alt="Favoritos"><br><em>Aba Favoritos: seus veículos e opções em um só lugar</em></td>
    <td align="center" width="50%"><img src="images/menu-vehicle.png" alt="Veículo"><br><em>Aba Veículo: gere entre 329 modelos</em></td>
  </tr>
  <tr>
    <td align="center" width="50%"><img src="images/snow-night.jpg" alt="Neve à noite"><br><em>Neve à noite (aba Mundo)</em></td>
    <td align="center" width="50%"><img src="images/snow-day.jpg" alt="Neve de dia"><br><em>Neve de dia (aba Mundo)</em></td>
  </tr>
  <tr>
    <td align="center" colspan="2"><img src="images/snow-tracks.jpg" alt="Marcas de pneu na neve" width="50%"><br><em>Marcas de pneu na neve (aba Mundo)</em></td>
  </tr>
</table>

## Início rápido

1. Abra o jogo e carregue o modo História.
2. Execute o `gta6trainer.exe`. Mantenha `gta6trainer.dll` e `gta6trainer-cli.exe` na mesma pasta.
3. O trainer se injeta sozinho no jogo. Para escolher a janela você mesmo, desligue a injeção automática no menu **Opções**, selecione a janela e clique em **Injetar DLL**.
4. No jogo, aperte **Insert** ou **Home** para abrir o menu. Aperte **Esc** ou clique no **X** para fechar.
5. Para remover o trainer sem fechar o jogo, clique em **Descarregar DLL** ou simplesmente feche o `gta6trainer.exe`. Ao fechar, o loader descarrega o trainer de todos os jogos em que ele foi injetado.

Injete no jogo, não no launcher dele. Enquanto o menu está aberto, o jogo não lê o teclado nem o mouse. O modo nativo experimental do Tequila também funciona, menos a **Neve**.

## Avisos do antivírus

É comum os antivírus acusarem trainers de jogos por engano (falso positivo), e com este não é diferente. O Windows Defender pode chamá-lo de `Wacatac`, `Bearfoos` ou algo parecido. Isso acontece porque um trainer injeta uma DLL em outro programa, como alguns malwares fazem, e porque estes arquivos não têm certificado de assinatura de código. Todo o código-fonte está neste repositório, então você pode lê-lo ou compilar o trainer você mesmo.

1. Baixe o trainer somente da [página de releases](https://github.com/dliedke/gta6trainer/releases) e compare o SHA-256 do ZIP com o que está nas notas da versão. Se for diferente, apague o arquivo.
2. Crie uma pasta só para o trainer e exclua da verificação apenas essa pasta. No PowerShell como administrador, com o seu caminho:

   ```powershell
   Add-MpPreference -ExclusionPath 'C:\Games\gta6trainer'
   ```

3. Extraia o ZIP nessa pasta. Se o antivírus já removeu algum arquivo, extraia de novo.

O Defender deixa de verificar a pasta excluída, então não guarde mais nada nela e nunca desligue o antivírus por completo. Para desfazer a exclusão:

```powershell
Remove-MpPreference -ExclusionPath 'C:\Games\gta6trainer'
```

Se você mesmo compila o trainer, exclua a pasta `build` do mesmo jeito.

## Novidades deste fork

- **Loja (experimental).** Compre casas, empresas e veículos com o dinheiro do jogo. Ative **Mais ofertas no app do celular** para comprar também pelo **Vice City Real Estate** no celular do personagem. Casas e empresas geram renda enquanto você joga. **Ir até lá** leva você a qualquer casa ou empresa, mesmo antes de comprar.

- **Sem limite de dinheiro.** O jogo só deixa você carregar US$ 20.000, e o BuckMe só guarda mais conforme a história avança. Ligue **Sem limite de dinheiro (bolso e BuckMe)** na aba Jogador, e cada um aceita até US$ 999.999.999. **Para manter o dinheiro depois de carregar o save, coloque esta opção nos favoritos (☆)**, marque **Ativar automaticamente as opções favoritas ao iniciar o trainer** na aba Favoritos e abra o trainer antes de carregar o save. Carregar um save com a opção desligada corta o dinheiro para os limites do jogo.

- **Forma do corpo.** Na aba Atributos, ligue **Mudar a forma do corpo (experimental)** e mova os controles de **gordura** e **músculos** para deixar a Lucia ou o Jason mais gordos, mais magros ou mais musculosos, cada um separadamente. Aparece na hora e nada vai para o seu save: ao desligar, o corpo original volta. Portado do Kerosene, que se baseia no Modmee Character Editor e na pesquisa de KLVS e Z-ROX.

- **Noclip.** Ligue **Noclip** na aba Jogador, ou dê um atalho a ele, para voar através de tudo, a pé ou em um veículo. WASD move na direção da câmera, Espaço / Ctrl sobem e descem, Shift acelera, Alt desacelera. Controle: analógico esquerdo, RT / LT sobem e descem, A acelera. Os controles aparecem na parte de baixo da tela enquanto você voa. Logo abaixo ficam **Velocidade do noclip** e **Transparência do noclip**. Ao desligar, você cai de onde estiver, e nada machuca você até pousar. Portado do [Kerosene](https://github.com/ACDevkit/Kerosene).

- **Neve.** Ligue **Neve (experimental)** na aba Mundo. Flocos grandes e leves caem, e as ruas, os telhados, os carros e as plantas ficam brancos em poucos segundos, de dia e de noite. Os controles **Quantidade de neve caindo** e **Neve no chão** ajustam a intensidade. As pessoas deixam pegadas e os veículos, marcas de pneu, e enquanto tem neve não chove. Ao desligar, a neve derrete. É só um efeito visual: as ruas não ficam escorregadias, e ele reduz um pouco o desempenho.

- **Pesquisa.** Digite na caixa **Pesquisar (Ctrl+F)** no topo do menu para achar qualquer opção em qualquer aba. As caixas de seleção podem ser ligadas direto nos resultados; os outros resultados abrem a aba e destacam o controle. Clique na caixa vazia para ver as pesquisas recentes.

- **Favoritos.** Clique na estrela ☆ ao lado de uma opção para adicioná-la aos favoritos. A aba **Favoritos** aparece quando você tem pelo menos um.

- **Atalhos para opções.** Clique com o botão direito em uma opção em qualquer aba, ou use **Configurações > Atalhos de opções**, e aperte uma tecla (combinações com Ctrl, Shift e Alt também funcionam). A tecla passa a ligar e desligar essa opção dentro do jogo, e uma mensagem curta no jogo mostra o novo estado. Ótimo para o **Super pulo** (aba Jogador) e a **Munição explosiva** (aba Armas), as duas trazidas do Kerosene.

- **Teleporte para contatos.** A seção **Contatos** da aba Mapa tem um botão para cada um: **Teleportar para Yasmani**, **Tyrone**, **Randy** e **Moses**, chegando no mesmo lugar que um waypoint no ícone deles no mapa. Clique com o botão direito em um botão para definir um atalho, como nas opções. Em uma instalação nova, eles já vêm em **Ctrl+F1** a **Ctrl+F4**, nessa ordem.

- **Ativar favoritos ao iniciar.** Na aba Favoritos, marque **Ativar automaticamente as opções favoritas ao iniciar o trainer**. Quando o jogo estiver pronto, seus favoritos são ativados um de cada vez.

- **Injeção automática.** O loader se injeta no jogo assim que o encontra. Ele espera o jogo estar rodando há uns 15 segundos. Se você descarregar o trainer manualmente, ele não é injetado de novo na mesma janela do jogo.

- **Pausa enquanto o menu está aberto.** Marque **Opções > Pausar o jogo (Esc) antes de mostrar o trainer** no loader. Ao abrir o trainer pela tecla de atalho, ele aperta Esc no jogo primeiro, e ao fechar o menu aperta Esc de novo para continuar. Use só quando o jogo não estiver pausado, senão o Esc tira a pausa.

- **Controle.** Segure **RT (R2)** e aperte **direcional para a esquerda** para abrir ou fechar o menu. O direcional e os dois analógicos percorrem o menu (quanto mais você inclina o analógico, mais rápido), **A (×)** seleciona, **B (○)** volta ou fecha o menu, **LB / RB (L1 / R1)** trocam de aba e **Y (△)** adiciona ou remove dos favoritos o item destacado. **X (□)** em um veículo abre as cores do favorito. Em um controle deslizante, o direcional ou um analógico esquerda / direita muda o valor. Desative o atalho em **Configurações**.

- **Atualizações automáticas.** Ao abrir, o loader procura uma versão nova no GitHub, mostra as novidades e pergunta antes de instalar. Ele confere o download, descarrega o trainer, troca os arquivos e reinicia. Desative com **Opções > Procurar atualizações ao iniciar**, ou verifique na hora com **Opções > Procurar atualizações agora**. Uma versão recusada não é oferecida de novo ao iniciar.

- **Mais idiomas.** Inglês, chinês simplificado, alemão, francês, espanhol, italiano, português do Brasil, holandês, japonês e árabe.

- **Descarregar ao fechar.** Fechar o `gta6trainer.exe` descarrega o trainer dos jogos em que ele foi injetado.

- **Ícone do trainer.** Os programas usam o ícone do GTA VI com um selo “T” vermelho.

- Novas teclas do menu: **Insert**/**Home** abrem o menu e **End** teleporta para o waypoint. Você pode trocá-las em **Configurações**.

- Caixa **Modo deus** na aba **Jogador** e **Munição infinita (todas as armas)** na aba **Armas**.

## Recursos

| Aba | Destaques |
| --- | --- |
| Loja | Experimental. Compre imóveis e veículos aqui ou pelo app opcional do celular. Recolha os rendimentos manualmente ou a cada 5 minutos de jogo. As compras valem para todos os seus saves. |
| Jogador | Modo deus, vida e colete, fôlego infinito, nível de procurado e nunca procurado, corrida rápida, invisibilidade, sem ragdoll, morte com um tiro, arma de teleporte, super pulo, noclip, depósitos no banco BuckMe, sem limite para o bolso e o BuckMe |
| Atributos | Níveis do personagem, forma do corpo (gordura e músculos), perfil criminal e pontuação, relacionamento (ambos podem ser travados) e dinheiro |
| Veículo | Gerar entre 329 modelos por categoria, com favoritos e recentes, pintura (cor primária e secundária), reparo, reparo e limpeza automáticos, boost, nitro, pneus à prova de balas, combustível infinito, portas, luzes, velocímetro na tela |
| Armas | Pegar e equipar armas, coleções de armas, recarga de munição, munição infinita e munição explosiva |
| Mapa | Teleporte para o waypoint e automático, locais salvos, coordenadas, desfazer teleporte |
| Mundo | Hora e clima, neve experimental (flocos leves que deixam as ruas brancas, efeito visual), velocidade do jogo (0.1x-2x), densidade de trânsito e pedestres, apagão, ações na área próxima |
| Scripts | Suas próprias abas e automações em Lua |
| Configurações | Idioma, teclas do menu, tecla do waypoint e atalhos de opções |

A interface está disponível em inglês, chinês simplificado, alemão, francês, espanhol, italiano, português do Brasil, holandês, japonês e árabe. Por padrão ela segue o idioma de exibição do Windows e, se não houver, usa inglês. Para escolher outro, use **Idioma** no loader. Sua escolha, seus favoritos e suas configurações ficam salvos na sua conta do Windows.

## Scripts Lua

Coloque arquivos `.lua` em `%LOCALAPPDATA%\gta6master\scripts` e clique em **Recarregar scripts** na aba **Scripts**. Os scripts podem adicionar abas, ligar e desligar opções do trainer, chamar Natives do jogo e ler a memória. Veja a [referência de Lua](lua-scripting.md) (em inglês) e os [exemplos](../examples/).

## Linha de comando

```powershell
.\gta6trainer-cli.exe list
.\gta6trainer-cli.exe attach <PID>
.\gta6trainer-cli.exe detach <PID>
```

## Solução de problemas

- Os logs ficam em `%LOCALAPPDATA%\gta6master\logs\gta6master-<PID>.log`. A aba **Logs** mostra as mensagens mais recentes.
- Se as opções continuarem cinza, o jogo ainda está carregando. Espere um pouco. O trainer continua tentando por alguns minutos depois da injeção.
- Muitos recursos ainda não foram totalmente testados no jogo. Por favor, avise sobre qualquer coisa que não funcione direito.

## Compilação

Você precisa do Visual Studio com a carga de trabalho “Desenvolvimento para desktop com C++” e do CMake 3.24 ou mais recente.

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
```

Os programas são gerados em `build\bin\Release`. O GitHub Actions também gera um ZIP de Release a cada push no `main`.

## Créditos

- **[oakboat/gta6master](https://github.com/oakboat/gta6master)**, de oakboat e colaboradores, é o trainer original. Quase tudo aqui vem desse projeto. Deixe uma estrela e apoie.
- **[Dear ImGui](https://github.com/ocornut/imgui)**, **[MinHook](https://github.com/TsudaKageyu/minhook)** e **[Lua](https://www.lua.org/)** são usados sob suas próprias licenças, que vêm no ZIP da release.
- Os endereços de algumas casas e negócios da loja se baseiam nos dados de lugares do **[gtadb.org](https://map.gtadb.org)** e colaboradores ([CC BY 4.0](https://creativecommons.org/licenses/by/4.0/), movidos para a rua em frente) e no **[GTAVIMap](https://jeanropke.github.io/GTAVIMap/)**, de jeanropke.

## Dica: o final feliz

GTA VI tem um final feliz, **Dois Anos Depois** (Two Years Later), em que Jason e Lucia sobrevivem e ficam juntos com o filho. Abaixo há spoilers do fim da história.

<details>
<summary>Como conseguir o final <b>Dois Anos Depois</b></summary>

**1. Requisitos antes da última missão**

| Requisito | Necessário | No trainer |
| --- | --- | --- |
| Relacionamento | 🔥 Pegando Fogo (4/4) | Aba **Atributos**: coloque **Pontos de relacionamento** em 100, clique em **Aplicar relacionamento** e ligue **Travar o relacionamento** |
| Perfil criminal do Jason | Profissional | Aba **Atributos**: escolha **Profissional** em **Perfil do Jason** e ligue **Travar o perfil do Jason** |
| Perfil criminal da Lucia | Profissional | Aba **Atributos**: escolha **Profissional** em **Perfil da Lucia** e ligue **Travar o perfil da Lucia** |
| Poupança familiar no BuckMe | US$ 2.000.000 | Aba **Jogador**, **BuckMe (banco)**: deposite o dinheiro e depois passe para a poupança familiar no jogo |

O dinheiro precisa estar depositado na poupança familiar. Dinheiro nas contas individuais não conta.

**2. Escolhas na missão final**

1. Atire no Méndez e recuse o acordo dele.
2. Na ponte, escolha **Fugir a nado** (Swim for It).
3. Quando aparecer a opção **Sair** (Exit), saia do carro com a Lucia antes que o tempo acabe.
4. Jason precisa sair desarmado.

**3. O que acontece no final feliz?**

Jason é preso, Lucia consegue escapar e, dois anos depois, usa o dinheiro para conseguir a liberdade dele. Os dois vão embora juntos com o filho.

Se você já zerou, não precisa necessariamente começar de novo. Depois dos créditos, você ainda pode melhorar o perfil criminal e juntar dinheiro. Porém, o nível do relacionamento fica travado, então pode ser preciso um save anterior.

</details>
