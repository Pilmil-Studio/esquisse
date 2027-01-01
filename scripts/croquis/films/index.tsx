import React from "react";
import {
  registerRoot,
  Composition,
  AbsoluteFill,
  Img,
  Audio,
  staticFile,
  useCurrentFrame,
  Sequence,
  interpolate,
} from "remotion";
import { FlashCut } from "./FlashCut";
const ease = (t: number) => 1 - Math.pow(1 - Math.max(0, Math.min(1, t)), 3);
const ink = "#141413",
  paper = "#f9f8f6";
const picture = (file: string, z = 1, x = 50, y = 50) => (
  <Img
    src={staticFile(file)}
    style={{
      width: "100%",
      height: "100%",
      objectFit: "cover",
      objectPosition: x + "% " + y + "%",
      transformOrigin: x + "% " + y + "%",
      transform: "scale(" + z + ")",
    }}
  />
);
const words = (s: string, t: number, top: number, big = false) => (
  <div
    style={{
      position: "absolute",
      top,
      left: 72,
      opacity: ease(t / 8),
      transform: "translateY(" + (1 - ease(t / 13)) * 55 + "px)",
      fontFamily: "B",
      fontWeight: 720,
      fontSize: big ? 116 : 68,
      lineHeight: 1.04,
      letterSpacing: big ? -5 : -2,
      color: paper,
    }}
  >
    {s.split("|").map((v) => (
      <div
        key={v}
        style={{
          width: "fit-content",
          padding: "8px 26px 15px",
          background: ink,
        }}
      >
        {v}
      </div>
    ))}
  </div>
);
const Film = ({ id }: { id: string }) => {
  const f = useCurrentFrame(),
    tree = id === "Olivier",
    studio = id === "Atelier",
    name = tree ? "olivier" : "paysage",
    t = f - 48;
  let content;
  if (f >= 288) {
    const p = ease((f - 288) / 17);
    content = (
      <AbsoluteFill style={{ background: ink }}>
        <div style={{ height: 940, overflow: "hidden" }}>
          {picture(
            studio ? "2_dessin.png" : name + "/final.png",
            1.18 + 0.001 * f,
            50,
            tree ? 58 : 53,
          )}
        </div>
        <div
          style={{
            padding: "65px 80px",
            transform: "translateY(" + (1 - p) * 75 + "px)",
            opacity: p,
            color: paper,
          }}
        >
          <div
            style={{
              display: "flex",
              gap: 32,
              alignItems: "center",
              font: "730 152px B",
              letterSpacing: -8,
            }}
          >
            <Img src={staticFile("icone-128.png")} width={130} />
            Esquisse
          </div>
          <div style={{ font: "520 57px I", marginTop: 22 }}>
            {studio
              ? "Sans compte. Sans publicité."
              : tree
                ? "Un carnet de dessin libre."
                : "Dessiner hors ligne."}
          </div>
          <div style={{ font: "650 44px I", marginTop: 66, color: "#edb860" }}>
            Android　/　esquisse.pilmil.org
          </div>
        </div>
      </AbsoluteFill>
    );
  } else if (studio) {
    const i = f < 60 ? 0 : f < 132 ? 1 : f < 204 ? 2 : 3,
      a = f - [0, 60, 132, 204][i];
    content = (
      <>
        {picture(
          ["2_dessin.png", "3_brosses.png", "4_couleurs.png", "2_dessin.png"][
            i
          ],
          [
            1.37 - a * 0.004,
            1.15 + a * 0.002,
            1.22 + a * 0.002,
            1.38 - a * 0.004,
          ][i],
          i === 0 ? 66 : 50,
          i === 1 || i === 2 ? 18 : 56,
        )}
        {words(
          [
            "Dessiner|hors ligne",
            "Choisir la brosse",
            "Trouver le bon bleu",
            "Une côte à soi.",
          ][i],
          a + 3,
          i === 1 || i === 2 ? 1380 : 220,
          i === 0,
        )}
      </>
    );
  } else if (f < 48) {
    content = (
      <>
        {picture(
          name + "/final.png",
          1.55 - 0.009 * f,
          tree ? 47 : 60,
          tree ? 58 : 52,
        )}
        {words(
          tree ? "Un rameau.|317 traits." : "Du relief|au crayon.",
          f + 4,
          218,
          true,
        )}
      </>
    );
  } else {
    const idx = Math.floor(
      tree
        ? interpolate(t, [0, 68, 162, 220], [1, 24, 76, 105])
        : interpolate(t, [0, 68, 124, 220], [5, 76, 87, 144]),
    );
    const n = t >= 220 ? "final" : idx,
      phase = t < 68 ? 0 : t < 148 ? 1 : 2;
    const label = tree
      ? ["Les touches de vert", "Les contours", "Les nervures"]
      : ["Hachurer les pentes", "Tracer les crêtes", "Ajouter les herbes"];
    const z = tree
      ? 1.05 + 0.38 * Math.sin((Math.PI * t) / 240)
      : 1 + 1.15 * (1 - ease(t / 148));
    content = (
      <>
        {picture(name + "/" + n + ".png", z, tree ? 46 : 50, tree ? 61 : 66)}
        {t < 205 && words(label[phase], t - [0, 68, 148][phase], 220)}
        {t < 218 && (
          <div
            style={{
              position: "absolute",
              bottom: 310,
              left: 75,
              color: paper,
              background: ink,
              padding: "12px 23px",
              font: "500 36px I",
            }}
          >
            Rejeu accéléré · {3 * idx} traits
          </div>
        )}
      </>
    );
  }
  return (
    <AbsoluteFill style={{ background: ink, overflow: "hidden" }}>
      <style>{`@font-face{font-family:B;src:url("${staticFile("bricolage-grotesque-latin-wght-normal.woff2")}")}@font-face{font-family:I;src:url("${staticFile("instrument-sans-latin-wght-normal.woff2")}")}`}</style>
      {content}
      {(studio ? [60, 132, 204, 288] : [48, 288]).map((k) => (
        <Sequence key={k} from={k - 3} durationInFrames={8}>
          <FlashCut duration={8} />
        </Sequence>
      ))}
      <Audio src={staticFile("foley.wav")} />
    </AbsoluteFill>
  );
};
registerRoot(() => (
  <>
    {["Olivier", "Relief", "Atelier"].map((id) => (
      <Composition
        key={id}
        id={id}
        component={Film}
        defaultProps={{ id }}
        width={1080}
        height={1920}
        fps={24}
        durationInFrames={360}
      />
    ))}
  </>
));
