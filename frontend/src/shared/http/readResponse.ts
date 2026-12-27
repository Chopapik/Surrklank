import { z } from 'zod';

const errorResponseSchema = z.object({ message: z.string().optional(), detail: z.string().optional() });

// Takes the pending request, so a stopped application gives the same clear message everywhere
// instead of the browser's "Failed to fetch". The backend writes its errors for the page.
export async function readResponse(request: Promise<Response>, fallbackMessage: string): Promise<unknown> {
  const response = await request.catch(() => {
    throw new Error('Brak połączenia z aplikacją. Uruchom ją (python3 run.py) i spróbuj ponownie.');
  });
  const data: unknown = await response.json().catch(() => null);
  if (!response.ok) {
    const error = errorResponseSchema.safeParse(data);
    throw new Error(error.success ? error.data.message ?? error.data.detail ?? fallbackMessage : fallbackMessage);
  }
  return data;
}
